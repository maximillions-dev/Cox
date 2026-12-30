#!/usr/bin/env python3
"""Run generated ARM64 ELF programs under qemu-aarch64 or on a Linux ARM64 host."""
import argparse
import os
from pathlib import Path
import platform
import shutil
import struct
import subprocess
import tempfile

from generative import cases

ROOT = Path(__file__).resolve().parents[1]
EX = ROOT / "examples"


def invoke(argv, data=b"", **kwargs):
    p = subprocess.run(argv, input=data, capture_output=True, timeout=40, **kwargs)
    return p.returncode, p.stdout, p.stderr


def check_elf(path):
    image = path.read_bytes()
    assert image[:7] == b"\x7fELF\x02\x01\x01"
    assert struct.unpack_from("<HH", image, 16) == (3, 183)  # ET_DYN, EM_AARCH64
    entry, phoff = struct.unpack_from("<QQ", image, 24)
    stride, count = struct.unpack_from("<HH", image, 54)
    segments = [struct.unpack_from("<II6Q", image, phoff + i * stride) for i in range(count)]
    assert all(s[0] != 3 for s in segments)  # No external loader.
    rx, rw = [s for s in segments if s[0] == 1]
    assert rx[1] == 5 and rw[1] == 6
    assert rx[3] <= entry < rx[3] + rx[5] <= rw[3]
    assert rx[7] >= 65536 and rw[7] >= 65536 and rw[3] % 65536 == 0
    assert any(s[0] == 0x6474E551 and s[1] == 6 for s in segments)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    parser.add_argument("--qemu", default=os.environ.get("QEMU"))
    parser.add_argument("--rounds", type=int, default=20)
    parser.add_argument("--stress", action="store_true", help="include large frames, branches and literals")
    parser.add_argument("--zig", help="also link ARM64 relocatable objects with Zig and run them")
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("--rounds must be positive")
    compiler = args.compiler.resolve()
    runner = []
    if args.qemu or platform.machine() not in ("aarch64", "arm64"):
        tool = shutil.which(args.qemu or "qemu-aarch64")
        if not tool:
            parser.error("install qemu-aarch64 or pass --qemu PATH")
        runner.append(tool)

    with tempfile.TemporaryDirectory(prefix="cox-arm64-") as folder:
        d = Path(folder)
        binary = d / "a.out"
        source = d / "main.cox"
        count = 0
        linked = 0
        if args.zig:
            zig = [args.zig, "cc", "-target", "aarch64-linux-musl", "-static", "-O2"]
            hosts = [d / (s + ".o") for s in ("entry", "runtime")]
            for host in hosts:
                subprocess.run([*zig, "-c", ROOT / "src" / (host.stem + ".c"), "-o", host],
                               check=True, timeout=120)

        def compare(name, program, argv=(), stdin=b"", expected=None, mode="run", link=False):
            nonlocal count, linked
            if mode == "run" and isinstance(program, str):
                source.write_text(program, encoding="utf-8")
                program = source
            vm = invoke([compiler, mode, program, *argv], stdin)
            if expected is None:
                assert vm[0] == 0 and not vm[2], (name, vm)
                expected = vm
            assert vm == expected, (name, "VM", vm, expected)
            cmd = [compiler, "build", "--target", "arm64"]
            if mode != "run":
                cmd.append("--" + mode)
            cmd.append(program)
            result = invoke([*cmd, "-o", binary], env=dict(os.environ, PATH=""))
            assert result == (0, b"", b""), (name, "build", result)
            check_elf(binary)
            native = invoke([*runner, binary, *argv], stdin)
            assert native == expected, (name, "ARM64", native, expected)
            count += 1
            if args.zig and link:
                obj, exe = d / "code.o", d / "linked"
                result = invoke([*cmd, "--object", "-o", obj], env=dict(os.environ, PATH=""))
                assert result == (0, b"", b""), (name, "object", result)
                assert struct.unpack_from("<HH", obj.read_bytes(), 16) == (1, 183)
                subprocess.run([*zig, *hosts, obj, "-o", exe], check=True, timeout=120)
                native = invoke([*runner, exe, *argv], stdin)
                assert native == expected, (name, "linked ARM64", native, expected)
                linked += 1

        compare("argv", EX / "hello.cox", ["Ceará"], expected=(0, "Hello, Ceará!\n".encode(), b""))
        compare("file I/O", EX / "playlist.cox", [EX / "playlist.txt"], link=True)
        compare("stdin", EX / "queue.cox", stdin=(EX / "queue.txt").read_bytes())
        compare("timestamps", EX / "shift.cox", ["-250"], (EX / "sample.lrc").read_bytes(), link=True)
        compare("enums", EX / "events.cox")
        compare("copy-on-write", EX / "life.cox", link=True)
        compare("sieve", EX / "sieve.cox", ["100000"])
        compare("filter", "(parse_int(it) or continue) * 2", mode="each", stdin=b"2\nbad\n21\n",
                expected=(0, b"4\n42\n", b""))
        compare("eval", "6 * 7", mode="eval", expected=(0, b"42\n", b""))
        compare("recursion", """fn add(n: int) -> int {
    if n == 0 { return 0 }
    return n + add(n-1)
}
fn main() { println(add(1000)) }""", expected=(0, b"500500\n", b""), link=True)
        for statement, why in [
                ("main()", "stack overflow"),
                ("var a = [1]; a[-1] = 9", "index out of bounds"),
                ("var a = [1]; let old = a; a[1] = 9", "index out of bounds"),
                ("assert(false)", "assertion failed")]:
            compare(statement, "fn main() {\n    " + statement + "\n}", link=True,
                    expected=(1, b"", f"cox: runtime error at line 2: {why}\n".encode()))
        compare("integer loop", """fn main() {
    var x = 17
    for i in 0..2_000_000 { x = (x * 48271 + i) % 2147483647 }
    println(x)
}""", expected=(0, b"1495447523\n", b""), link=True)
        compare("array", """fn main() {
    let n = 200_000
    var xs = repeat(0,n)
    for i in 0..n { xs[i] = (i * 17 + 3) % 1000003 }
    var total = 0
    for i in 0..n { total += xs[(i * 8191) % n] }
    println(total)
}""", expected=(0, b"92941158829\n", b""), link=True)
        for name, program, expected in cases(0xC0, args.rounds):
            compare(name, program, expected=expected, link=name == "seed 192")
        if args.stress:
            # Force an out-of-range unsigned scaled load and a far literal.
            locals_ = "".join(f"    let v{i} = {i}\n" for i in range(4200))
            compare("wide frame", "fn main() {\n" + locals_ + "println(v4199 + v6)\n}",
                    expected=(0, b"4205\n", b""), link=True)
            compare("distant literal", 'fn main() { println("first", len("' + 'x'*1100000 + '")) }',
                    expected=(0, b"first1100000\n", b""), link=True)
            compare("long branches", "fn main() { var t = 0; if len(args()) == 0 {\n"
                    + "t += 1\n"*50000 + "}\nprintln(t)\n}",
                    expected=(0, b"50000\n", b""))
        print(f"Passed {count} ARM64 executables, {linked} linked objects and all VM comparisons")


if __name__ == "__main__":
    main()
