#!/usr/bin/env python3
"""Compare the bundled CSV module with Python's csv writer and known byte frames."""
import argparse
import csv
from io import StringIO
from pathlib import Path
import random
import subprocess
from tempfile import TemporaryDirectory


PROGRAM = '''
use "std/csv"

// A user function named after a library group must not break this import.
fn strings() -> int { return 42 }

fn main() -> int {
    assert(strings() == 42)
    let path = get(args(), 0) or return 2
    let input = read(path) or return 3
    let rows = csv_parse(input) or return 4
    for row in rows {
        print(len(row), ":")
        for field in row { print(len(field), ":", field) }
        println()
    }
    print(csv_encode(rows))
    return 0
}
'''


def encode(rows):
    text = StringIO(newline="")
    csv.writer(text).writerows(rows)
    return text.getvalue().encode()


def expected(rows):
    # Check decoded field counts, byte lengths and contents separately from
    # the CSV rendering so complementary parser and encoder bugs cannot hide.
    out = bytearray()
    for row in rows:
        out.extend(f"{len(row)}:".encode())
        for field in row:
            raw = field.encode()
            out.extend(f"{len(raw)}:".encode() + raw)
        out.extend(b"\n")
    out.extend(encode(rows))
    return bytes(out)


def cases():
    yield b"", 0, b""
    yield b"\xff,\x00", 0, b"2:1:\xff1:\x00\n\xff,\x00\r\n"
    yield b'\n""\r,\r\n,,', 0, expected([[], [""], ["", ""], ["", "", ""]])
    yield b'a,"b""c"\rd,"e\r\nf"\n"x",', 0, expected([["a", 'b"c'], ["d", "e\r\nf"], ["x", ""]])
    rng = random.Random(149)
    alphabet = 'abc😀ç,,""\r\n \0'
    rows = [[
        "".join(rng.choices(alphabet, k=rng.randrange(32)))
        for _ in range(rng.randrange(8))
    ] for _ in range(512)]
    rows.append(["a" * 65537, '"' * 8192, "\r\n" * 4096])
    yield encode(rows), 0, expected(rows)
    for malformed in [b'"', b'"""', b'b"a', b'"x"z', b'good,ok\r\n"missing\nend', b'"a" ,b']:
        yield malformed, 4, b""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    parser.add_argument("--vm-only", action="store_true")
    parser.add_argument("--arm64", action="store_true")
    parser.add_argument("--qemu", help="optional qemu-aarch64 runner for --arm64")
    args = parser.parse_args()
    compiler = args.compiler.resolve()
    target = ["--target", "arm64"] if args.arm64 else []
    runner = [args.qemu] if args.qemu else []
    with TemporaryDirectory() as folder:
        src = Path(folder) / "reader.cox"
        exe = Path(folder) / "reader"
        src.write_text(PROGRAM, encoding="utf-8")
        commands = [[compiler, "run", src]]
        if not args.vm_only:
            subprocess.run([compiler, "build", *target, src, "-o", exe], cwd=folder, check=True, timeout=10)
            commands.append([*runner, exe])
        data = Path(folder) / "input.csv"
        count = 0
        for raw, status, out in cases():
            data.write_bytes(raw)
            for command in commands:
                p = subprocess.run([*command, data], cwd=folder, capture_output=True, timeout=30)
                if (p.returncode, p.stdout, p.stderr) != (status, out, b""):
                    raise AssertionError((command, raw[:120], p.returncode, p.stdout[:120], p.stderr[:300]))
                count += 1
    print(f"{count} CSV checks passed, including 513 generated rows and malformed quotes")


if __name__ == "__main__":
    main()
