#!/usr/bin/env python3
"""Compare Cox binary64 conversion to Python, including halfway inputs."""
import argparse
import math
import random
import struct
import subprocess
import tempfile
from pathlib import Path

PROGRAM = """fn main() {
    while true {
        let row = line() or break
        let output = match parse_float(row) {
            some(x) => text(x),
            none => "invalid",
        }
        println(output)
    }
}
"""


def halfway(m, e):
    """Neighbors of the exact midpoint (m + 1/2) * 2**e in decimal.

    Make the last digit more than 768 places from the first so even the
    subnormal boundaries test the sticky bit of a long decimal expansion.
    """
    power = e - 1
    coefficient = (2*m + 1) * 2**max(power, 0) * 5**max(-power, 0)
    for delta in (-1, 0, 1):
        yield f"{coefficient * 10**800 + delta}e{min(power, 0) - 800}"


def inputs(rounds):
    yield from (
        "-0", "+0.00", "-0e99999999", "0.1", "-0.100", "2E-7", "+31.400e+1",
        "9007199254740993.0", "9007199254740995.0", "1e99999999", "-1e-99999999",
        "0." + "0"*4096 + "25e4096", "1" + "0"*4096 + "e-4096",
    )
    # Zero, subnormals, the smallest normal binade, 1.0 and largest finite.
    for e in (-1074, -53, -52, 0, 971):
        for m in ((1 << 52), (1 << 52) + 1, (1 << 53) - 1):
            yield from halfway(m, e)
    for m in (0, 1, (1 << 52) - 1):
        yield from halfway(m, -1074)

    # Boundaries at powers of two have uneven rounding intervals. Powers of
    # ten exercise carries from the final decimal place into the exponent.
    for x in [2.0**e for e in range(-1074, 1024)] + [float(f"1e{e}") for e in range(-323, 309)]:
        for v in (math.nextafter(x, 0.0), x, math.nextafter(x, math.inf)):
            yield repr(v)

    rng = random.Random(5)
    for _ in range(rounds):
        x, = struct.unpack(">d", rng.getrandbits(64).to_bytes(8, "big"))
        if math.isfinite(x):
            yield repr(x)
        yield f"{rng.randrange(10**25)}e{rng.randint(-352, 285)}"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    parser.add_argument("--vm-only", action="store_true")
    parser.add_argument("--arm64", action="store_true")
    parser.add_argument("--qemu")
    parser.add_argument("--rounds", type=int, default=1000)
    args = parser.parse_args()
    compiler = args.compiler.resolve()
    samples = list(inputs(args.rounds))
    expected = []
    for sample in samples:
        x = float(sample)
        expected.append(repr(x).replace("e-0", "e-") if math.isfinite(x) else "invalid")
    for bad in ("", ".", "3.", ".2", " 2", "2 ", "1_0", "e1", "3e-", "1e+",
                "1e2.0", "++5", "1.0\x00", "0x1p3", "nan", "inf", "-Infinity"):
        samples.append(bad)
        expected.append("invalid")
    data = ("\n".join(samples) + "\n").encode("ascii")

    def check(cmd):
        out = subprocess.check_output(cmd, input=data, timeout=45).decode("ascii").splitlines()
        if len(out) != len(expected):
            raise AssertionError(f"{cmd}: expected {len(expected)} lines, got {len(out)}")
        for raw, want, got in zip(samples, expected, out):
            if want != got:
                raise AssertionError(f"{cmd}: input {raw!r} expected {want}, got {got}")

    with tempfile.TemporaryDirectory() as tmp:
        source = Path(tmp) / "parse.cox"
        source.write_text(PROGRAM, encoding="ascii")
        check([compiler, "run", source])
        if not args.vm_only:
            binary = Path(tmp) / "parse"
            target = ["--target", "arm64"] if args.arm64 else []
            subprocess.run([compiler, "build", *target, source, "-o", binary], check=True)
            check([args.qemu, binary] if args.qemu else [binary])
    print(f"{len(samples)} binary64 decimal checks passed")


if __name__ == "__main__":
    main()
