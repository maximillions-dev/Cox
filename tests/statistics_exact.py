#!/usr/bin/env python3
"""Compare Cox reductions to independently computed exact rational results."""
from fractions import Fraction
from pathlib import Path
from tempfile import TemporaryDirectory
import argparse
import math
import random
import struct
import subprocess

ap = argparse.ArgumentParser()
ap.add_argument('compiler', type=Path)
mode = ap.add_mutually_exclusive_group()
mode.add_argument('--vm-only', action='store_true')
mode.add_argument('--arm64', action='store_true')
ap.add_argument('--qemu')
opts = ap.parse_args()
cox = opts.compiler.resolve()
rng = random.Random(501)
cases = [
    [1e308, -1e308, 1e-320], [1e308, 1e308, -1e308],
    [2**53, 2**53+2, 2**53+2], [-(2**63), 2**63-1],
    [5e-324, 0.0], [5e-324, 1e-323], [-5e-324, -0.0],
    [0.1, 0.2, 0.3], [1e16, -1e16, -1.0], [2**63-1]*10,
]
for _ in range(200):
    n = rng.randint(2, 27)
    cases.append([rng.randrange(-2**63, 2**63) for _ in range(n)])
    floats = []
    while len(floats) < n:
        x = struct.unpack('>d', rng.randbytes(8))[0]
        if math.isfinite(x):
            floats.append(x)
    cases.append(floats)
    cases.append(floats + [-x for x in floats] + [5e-324])

def emit(values):
    xs = sorted(map(Fraction, values))
    n = len(xs)
    total = sum(xs)
    med = (xs[(n-1)//2] + xs[n//2]) / 2
    data = repr(values)
    yield f'stats.mean({data}) or 0.0', float(total/n)
    yield f'stats.median({data}) or 0.0', float(med)
    if type(values[0]) is float:
        try:
            rounded = float(total)
        except OverflowError:
            return
        yield f'stats.sum({data})', rounded

def check(command, pairs):
    result = subprocess.run(command, check=True, timeout=60, capture_output=True)
    got = result.stdout.splitlines()
    assert len(got) == len(pairs)
    for (expr, expected), raw in zip(pairs, got):
        if float(raw).hex() != expected.hex():
            raise AssertionError((expr, raw, expected.hex()))

count = 0
with TemporaryDirectory() as tmp:
    src = Path(tmp) / 'stat.cox'
    exe = Path(tmp) / 'stat'
    for start in range(0, len(cases), 80):
        pairs = [p for values in cases[start:start+80] for p in emit(values)]
        count += len(pairs)
        body = ''.join(f'    println({expr})\n' for expr, _ in pairs)
        src.write_text('fn main() {\n' + body + '}\n')
        check([cox, 'run', src], pairs)
        if not opts.vm_only:
            target = ['--target','arm64'] if opts.arm64 else []
            subprocess.run([cox,'build',*target,src,'-o',exe],check=True)
            check(([opts.qemu] if opts.qemu else [])+[exe], pairs)
print(f'{count} statistics results matched exact rational references')
