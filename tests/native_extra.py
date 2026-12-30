#!/usr/bin/env python3
"""Exercise constant divisors, register lifetimes and indexed access on each engine."""
import argparse
import random
import tempfile
from pathlib import Path

from generative import run, trunc_div

MIN = -(1 << 63)
MAX = (1 << 63) - 1


def divisions():
    # The dividend comes from a loop, so the optimizer cannot fold the result.
    # Check powers of two, both adjacent values and unrelated divisors.
    rng = random.Random(0xC0)
    divisors = {2**k + delta for k in range(1, 63) for delta in (-1, 0, 1)}
    divisors.add(MAX)
    divisors.update(rng.randint(1, MAX) for _ in range(64))
    for d in sorted(divisors):
        samples = {MIN, MIN + 1, -1, 0, 1, MAX - 1, MAX}
        for multiple in (-d, d, trunc_div(MIN, d)*d, trunc_div(MAX, d)*d):
            samples.update(multiple + delta for delta in (-1, 0, 1))
        samples.update(rng.randint(MIN, MAX) for _ in range(16))
        xs = sorted(x for x in samples if MIN <= x <= MAX)
        qs = [trunc_div(x, d) for x in xs]
        rs = [x - q*d for x, q in zip(xs, qs)]
        yield len(xs), f"""
fn divide{d}() {{
    let quotients = {qs}
    let remainders = {rs}
    for i, x in {xs} {{
        assert(x / {d} == quotients[i])
        assert(x % {d} == remainders[i])
    }}
}}
""", f"    divide{d}()"


# Each call has several active locals. The caller's aliases and accumulators
# must survive calls, writes, short-circuit branches and operand reordering.
LOOPS = r"""
fn weigh(a: int, b: int, c: int) -> int {
    var result = 0
    for i in 0..3 {
        result += a * (b + i) + c * (a + i)
    }
    return result
}
fn main() {
    let bytes = "\x00\xfeA\xff"
    var xs = [7, -3, 20, 0]
    let saved = xs
    var flags = repeat(false, len(xs))
    let old_flags = flags
    var total = 0
    for i in 0..len(bytes) {
        xs[i] = xs[i] + bytes[i] * (i + 1)
        flags[i] = i == 0 || xs[i] > 500
        if flags[i] { total += weigh(xs[i], saved[i], bytes[i]) }
    }
    for i, x in saved {
        assert(!old_flags[i])
        assert(xs[i] == x + bytes[i] * (i + 1))
    }
    println(total)
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler")
    parser.add_argument("--vm-only", action="store_true")
    parser.add_argument("--arm64", action="store_true", help="compile for AArch64 Linux")
    parser.add_argument("--qemu", help="optional qemu-aarch64 runner for --arm64")
    args = parser.parse_args()
    if args.qemu and not args.arm64:
        parser.error("--qemu requires --arm64")
    target = ["--target", "arm64"] if args.arm64 else []
    runner = [args.qemu] if args.qemu else []
    with tempfile.TemporaryDirectory() as directory:
        source = Path(directory) / "check.cox"
        binary = Path(directory) / "check"

        def check(code, expected):
            source.write_text(code, encoding="ascii")
            run([args.compiler, "run", str(source)], expected)
            if not args.vm_only:
                run([args.compiler, "build", *target, str(source), "-o", str(binary)], None)
                run([*runner, str(binary)], expected)
                binary.unlink()

        counts, functions, calls = zip(*divisions())
        code = "".join(functions) + "fn main() {\n" + "\n".join(calls) + "\n}\n"
        check(code, (0, b"", b""))
        total = 0
        for i, (b, c) in enumerate(zip([7, -3, 20, 0], b"\x00\xfeA\xff")):
            a = b + c*(i + 1)
            if i == 0 or a > 500:
                total += sum(a*(b + j) + c*(a + j) for j in range(3))
        check(LOOPS, (0, f"{total}\n".encode(), b""))

        for statement in [
            "xs[i] = 1", "let saved = xs\n    xs[i] = 1", "println(xs[i])",
            'let s = "ab"\n    println(s[i])',
        ]:
            for i in (MIN, -1, 2, MAX):
                code = f"fn main() {{\n    var xs = [0, 1]\n    var i = {i}\n    {statement}\n}}\n"
                line = 4 + statement.count("\n")
                error = f"cox: runtime error at line {line}: index out of bounds\n"
                check(code, (1, b"", error.encode()))
    print(f"{sum(counts)} signed division pairs, nested loops and 16 bounds traps passed")


if __name__ == "__main__":
    main()
