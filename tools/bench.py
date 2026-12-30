#!/usr/bin/env python3
"""End-to-end timings. Every measured sample starts a new process."""
from pathlib import Path
import argparse
import statistics
import subprocess
import tempfile
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("compiler")
parser.add_argument("--rounds", type=int, default=31)
args = parser.parse_args()
if args.rounds < 1:
    parser.error("--rounds must be positive")
compiler = Path(args.compiler).resolve()
examples = Path(__file__).resolve().parent.parent / "examples"


def measure(command, data=b"", expected=b""):
    times = []
    for i in range(args.rounds + 3):
        start = time.perf_counter_ns()
        result = subprocess.run(command, input=data, capture_output=True, check=True, timeout=30)
        elapsed = time.perf_counter_ns() - start
        if result.stdout != expected or result.stderr:
            raise SystemExit(f"unexpected output from {command}")
        if i >= 3:
            times.append(elapsed / 1e6)
    return statistics.median(times)


def clock(ms):
    return f"[{ms // 60000:02d}:{ms // 1000 % 60:02d}.{ms % 1000:03d}]line\n".encode()


def bench(name, directory, argv, data, expected):
    source = examples / (name + ".cox")
    program = directory / name
    check = measure([compiler, "check", source])
    build = measure([compiler, "build", source, "-o", program])
    vm = measure([compiler, "run", source, *argv], data, expected)
    native = measure([program, *argv], data, expected)
    size = program.stat().st_size
    print(f"{name:<10} {size:>9} {check:9.3f} {build:9.3f} {vm:9.3f} {native:9.3f}")


print(f"{compiler.stat().st_size:,} compiler bytes. Median ms, {args.rounds} samples after 3 warmups.")
print("example        bytes     check     build       run    native")
with tempfile.TemporaryDirectory() as tmp:
    directory = Path(tmp)
    bench("hello", directory, ["Motion"], b"", b"Hello, Motion!\n")
    bench("sum", directory, ["7", "skip", "-2"], b"", b"5\n")
    times = [1000 * i for i in range(1000)]
    bench("shift", directory, ["-250"], b"".join(map(clock, times)),
          b"".join(clock(max(0, t - 250)) for t in times))
