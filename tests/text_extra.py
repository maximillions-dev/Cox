#!/usr/bin/env python3
"""Runtime regression tests for redirected output, input boundaries and heap reuse."""
import argparse
import os
from pathlib import Path
import select
import subprocess
from tempfile import TemporaryDirectory

parser = argparse.ArgumentParser()
parser.add_argument("compiler", type=Path)
parser.add_argument("--vm-only", action="store_true")
args = parser.parse_args()
compiler = args.compiler.resolve()
checks = 0


def commands(name, source):
    path = folder / (name + ".cox")
    path.write_text(source, encoding="utf-8")
    yield [compiler, "run", path]
    if not args.vm_only:
        exe = folder / name
        subprocess.run([compiler, "build", path, "-o", exe], timeout=10, check=True)
        yield [exe]


def check(cmd, expected=b"", data=b"", status=0, err=b"", stdout=subprocess.PIPE):
    global checks
    p = subprocess.run(cmd, input=data, stdout=stdout, stderr=subprocess.PIPE, timeout=15)
    actual = (p.returncode, p.stdout, p.stderr)
    if actual != (status, expected, err):
        raise AssertionError(f"{cmd} returned {p.returncode}: {p.stderr[:200]!r}, "
                             f"stdout starts with {(p.stdout or b'')[:100]!r}")
    checks += 1


def prompt(cmd):
    """The program cannot finish until the driver sees its prompt and answers."""
    global checks
    with subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE) as p:
        try:
            if not select.select([p.stdout], [], [], 5)[0]:
                raise AssertionError(f"{cmd}: prompt did not flush before input")
            if os.read(p.stdout.fileno(), 6) != b"name? ":
                raise AssertionError(f"{cmd}: malformed prompt")
            out, err = p.communicate(input=b"Max\n", timeout=5)
            if p.returncode or out != b"Hello Max\n" or err:
                raise AssertionError(f"{cmd} returned {p.returncode}: {out!r}, {err!r}")
            checks += 1
        finally:
            if p.poll() is None:
                p.kill()


with TemporaryDirectory(prefix="cox-text-") as tmp:
    folder = Path(tmp)
    for command in commands("prompt", '''fn main() {
    print("name? ")
    let name = line() or return
    println("Hello ", name)
}'''):
        prompt(command)

    for command in commands("lines", '''fn main() {
    while true { let s = line() or break; println(s) }
}'''):
        # Each CR falls just before a possible 4096-byte read boundary.
        edge = b"x" * 4095 + b"\r\n" + b"y" * 4094 + b"\r\n"
        raw = edge + b"\n" + b"a\0b\n" * 4096 + b"last\r"
        check(command, raw.replace(b"\r\n", b"\n") + b"\n", raw)
        check(command)
        for size in (8191, 8192, 8193, 65537):
            s = b"z" * size
            check(command, b"before\n" + s + b"\nafter\n", b"before\n" + s + b"\nafter")

    for command in commands("flush", '''fn main() -> int {
    print("one")
    flush()
    flush()
    print("two")
    return 9
}'''):
        check(command, b"onetwo", status=9)
        if Path("/dev/full").exists():
            with open("/dev/full", "wb") as full:
                check(command, None, status=1, stdout=full,
                      err=b"cox: runtime error at line 2: I/O error\n")

    for command in commands("unwind", '''fn main() {
    print("previous output")
    assert(false)
}'''):
        check(command, b"previous output", status=1,
              err=b"cox: runtime error at line 3: assertion failed\n")

    for command in commands("reuse", '''fn main() {
    let empty: str? = none
    for n in [0,1,2,5,13,29,61,125,253,509,510,511,1024,4096] {
        let dirty = repeat(-1, n)
        if n > 0 { assert(dirty[n-1] == -1) }
        let refs = repeat("ok", n)
        assert(len(join(refs, "")) == 2 * n)
        let missing = repeat(empty, n)
        for x in missing { assert((x or "fallback") == "fallback") }
    }
    for turn in 0..3 {
        var a = [for i in 0..5000 => text(i)]
        let snapshot = a
        for i in 0..5000 { a[i] = a[i] + "!" }
        assert(snapshot[4999] == "4999" && a[1234] == "1234!")
        for i in 0..5000 { a[i] = "" }
        assert(join(a, "") == "")
    }
    for n in [1, 2, 5, 13, 29, 61, 125, 253, 509, 510, 511, 4096] {
        for i in 0..4 {
            let a = repeat(i % 2, n)
            for v in a { assert(v == i % 2) }
        }
    }
    println(-9223372036854775808, " ", text(9223372036854775807))
}'''):
        check(command, b"-9223372036854775808 9223372036854775807\n")

print(f"{checks} text and allocation checks passed")
