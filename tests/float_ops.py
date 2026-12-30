#!/usr/bin/env python3
"""Check binary64 arithmetic, casts and source locations against Python."""
import argparse
import math
from pathlib import Path
import random
import struct
import subprocess
import tempfile

PROGRAM = """struct Box { x: float }
const RATE = -1_2.5_0E-0_1

// Force some operands out of the register cache on both native targets.
fn mix(a: float, b: float, c: float, d: float,
       e: float, f: float, g: float, h: float) -> float {
    return (a*b + c*d) - (e*f + g*h)
}

fn pair(a: float, b: float) {
    println(a + b, "|", a - b, "|", a * b, "|", -a, "|", -b, "|",
            a == b, a != b, a < b, a <= b, a > b, a >= b)
    if b != 0.0 { println(a / b) }
}

fn main() {
    var x: float = 3.5
    x += 1.5
    x /= -2e0
    var box = Box(x)
    var xs = [2.5, -3.5]
    let snapshot = xs
    xs[0] *= RATE
    var weights = {"a": 5.0}
    let old = weights
    weights["a"] *= xs[0]
    box.x -= weights["a"]
    println(box.x, "|", xs[0], "|", snapshot[0], "|", old["a"])
    println(1.0000000000000002 * 0.9999999999999999 - 1.0)
    println(int(7.99), "|", int(-7.99), "|", int(-0.0))
    println(int(-9223372036854775808.0), "|", int(9223372036854774784.0))
    println(float(-9223372036854775808), "|", float(9223372036854775807))
    println(float(9007199254740993), "|", float(9007199254740995))
    var sum = 0.0
    for i in 0..64 {
        let u = float(i)
        if u == 0.0 || 1.0 / u > 0.0 {
            sum += mix(1.0, u, 2.0, u+1.0, 3.0, u+2.0, 4.0, u+3.0)
        }
    }
    println(sum)
    while true {
        let row = line() or break
        let values = split(row, " ")
        pair(parse_float(values[0]) or break, parse_float(values[1]) or break)
    }
}
"""

# Every operation is performed on a separate line inside a function so a
# wrong trap kind or source location fails, even if the program does exit.
TRAPS = [
    ("1.0 / 0.0", "division by zero"),
    ("-2.0 / -0.0", "division by zero"),
    ("0.0 / (5e-324 * 0.5)", "division by zero"),
    ("1e308 + 1e308", "float overflow"),
    ("-1e308 - 1e308", "float overflow"),
    ("-1e308 * 2.0", "float overflow"),
    ("1.0 / 5e-324", "float overflow"),
    ("int(9223372036854775808.0)", "float outside signed 64-bit range"),
    ("int(-9223372036854777856.0)", "float outside signed 64-bit range"),
    ("int(float(9223372036854775807))", "float outside signed 64-bit range"),
]

REJECT = [
    ("1 + 2.0", "expected int, found float"),
    ("2.0 + 1", "expected float, found int"),
    ("0.0 < 1", "expected float, found int"),
    ("2 == 2.0", "expected int, found float"),
    ("3.5 % 2.0", "requires integer operands"),
    ('float("1.0")', "parse_float"),
    ("1e309", "out-of-range float literal"),
    ("1.0_e2", "expected digits on both sides"),
    ("1e+_2", "expected digits on both sides"),
    ("1.2__3", "expected digits on both sides"),
]


def pairs(rounds):
    tiny = 2.0**-1074
    for a in (0.0, -0.0, tiny, -tiny, 2.0**-1022, 1.0, -1.0, 2.0**53):
        for b in (a, -a, 0.0, -0.0, 0.5, -2.0, 3.0):
            yield a, b
    yield 1.7976931348623157e308, 1.0
    yield 1.0, 1.7976931348623157e308
    yield 1.0, 2.0**-53
    yield 1.0, 3.0 * 2.0**-53
    rng = random.Random(0xC05)
    for _ in range(rounds):
        a, b = struct.unpack(">dd", rng.getrandbits(128).to_bytes(16, "big"))
        if b and all(math.isfinite(x) for x in (a, b, a + b, a - b, a * b, a / b)):
            yield a, b


def expected(a, b):
    flags = (a == b, a != b, a < b, a <= b, a > b, a >= b)
    values = (a + b, a - b, a * b, -a, -b)
    yield "|".join(map(repr, values)) + "|" + "".join(map(str, flags)).lower()
    if b:
        yield repr(a / b)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    parser.add_argument("--vm-only", action="store_true")
    parser.add_argument("--arm64", action="store_true")
    parser.add_argument("--qemu")
    parser.add_argument("--rounds", type=int, default=1000)
    args = parser.parse_args()
    compiler = args.compiler.resolve()
    target = ["--target", "arm64"] if args.arm64 else []
    runner = [args.qemu] if args.qemu else []
    cases = list(pairs(args.rounds))
    payload = "".join(f"{a!r} {b!r}\n" for a, b in cases).encode()
    lines = [
        "13.125|-3.125|2.5|5.0",
        "0.0",
        "7|-7|0",
        "-9223372036854775808|9223372036854774784",
        "-9.223372036854776e+18|9.223372036854776e+18",
        "9007199254740992.0|9007199254740996.0",
        repr(sum(-4.0*i - 16.0 for i in range(64))),
    ]
    for a, b in cases:
        lines.extend(expected(a, b))
    output = ("\n".join(lines) + "\n").replace("e-0", "e-").encode()

    with tempfile.TemporaryDirectory() as tmp:
        source = Path(tmp) / "ops.cox"
        binary = Path(tmp) / "ops"

        def exercise(program, data, status, stdout, stderr):
            source.write_text(program, encoding="ascii")
            commands = [[compiler, "run", source]]
            if not args.vm_only:
                subprocess.run([compiler, "build", *target, source, "-o", binary], check=True)
                commands.append([*runner, binary])
            for cmd in commands:
                r = subprocess.run(cmd, input=data, capture_output=True, timeout=45)
                if (r.returncode, r.stderr) != (status, stderr):
                    raise AssertionError((cmd, r.returncode, r.stderr, status, stderr))
                if r.stdout != stdout:
                    for i, (want, got) in enumerate(zip(stdout.splitlines(), r.stdout.splitlines()), 1):
                        if want != got:
                            raise AssertionError((cmd, i, want, got))
                    raise AssertionError((cmd, "output size", len(stdout), len(r.stdout)))

        exercise(PROGRAM, payload, 0, output, b"")
        for expr, error in TRAPS:
            code = 'fn main() {\n    println("before")\n    println(' + expr + ')\n}\n'
            exercise(code, b"", 1, b"before\n", f"cox: runtime error at line 3: {error}\n".encode())
        for expr, error in REJECT:
            source.write_text("fn main() { println(" + expr + ") }\n", encoding="ascii")
            r = subprocess.run([compiler, "check", source], capture_output=True, timeout=10)
            if r.returncode != 1 or r.stdout or error.encode() not in r.stderr:
                raise AssertionError((expr, error, r.returncode, r.stdout, r.stderr))

    print(f"{len(cases)} float pairs, {len(TRAPS)} traps and {len(REJECT)} diagnostics passed")


if __name__ == "__main__":
    main()
