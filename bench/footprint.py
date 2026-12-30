#!/usr/bin/env python3
"""Linux x86-64. Time fresh processes, checking all output against independent data."""
import argparse
import os
from pathlib import Path
import statistics
import subprocess
import tempfile
from memory import snapshot

ap = argparse.ArgumentParser()
ap.add_argument("compiler", type=Path)
ap.add_argument("--rounds", type=int, default=15)
ap.add_argument("--sample", action="store_true", help="Also sample smaps_rollup in five separate runs")
opts = ap.parse_args()
if opts.rounds < 1:
    ap.error('choose a positive number of rounds')
cox = opts.compiler.resolve()
root = Path(__file__).resolve().parents[1]
examples = root / 'examples'
env = os.environ.copy()
env.pop('CLOCK_PROFILE', None)

def timed(command, expected, stdin=b''):
    times, rss = [], []
    for i in range(-3, opts.rounds):
        p = subprocess.run([clock, *command], input=stdin, capture_output=True, env=env,
                           check=True, timeout=60)
        if p.stdout != expected or not p.stderr.startswith(b'\nCLOCK '):
            raise RuntimeError(f'Incorrect output for {command}')
        fields = p.stderr.split()
        if i >= 0:
            times.append(float(fields[1]))
            rss.append(int(fields[4]))
    return statistics.median(times), statistics.median(rss)

def sampled(command, data, expected):
    samples = []
    with tempfile.TemporaryFile() as stream:
        stream.write(data)
        for _ in range(5):
            stream.seek(0)
            samples.append(snapshot(command, stream, expected)['rss_kib'])
    return statistics.median(samples)

def report(example, args, data, expected):
    src = examples / (example + '.cox')
    exe = tmp / example
    build, _ = timed([cox, 'build', '--target', 'x86_64', src, '-o', exe], b'')
    vm, vmrss = timed([cox, 'run', src, *args], expected, data)
    native, nrss = timed([exe, *args], expected, data)
    if opts.sample:
        vmrss = sampled([cox, 'run', src, *args], data, expected)
        nrss = sampled([exe, *args], data, expected)
    print(f'{example:<8} {exe.stat().st_size:>6} {build:9.3f} {vm:9.3f} {native:10.3f} '
          f'{vmrss:10.0f} {nrss:10.0f}')

with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    clock = tmp / 'clock'
    subprocess.run(['cc','-O2',root/'bench/clock.c','-o',clock],check=True)
    print(subprocess.check_output([cox, '--version'],text=True).strip(), cox.stat().st_size, 'bytes')
    print(f'Medians of {opts.rounds} timed runs after 3 warmups.')
    print('RSS in KiB, median sampled maximum in five separate runs.' if opts.sample
          else 'Peak RSS in KiB from wait4, zero means unreported.')
    print('example   bytes  build ms     VM ms  native ms VM peakRSS AOT peakRSS')
    report('hello', [], b'', b'Hello, world!\n')
    report('count', [], b'Blue green BLUE red\n' * 25000,
           b'blue\t50000\ngreen\t25000\nred\t25000\n')
    data = tmp / 'plays.csv'
    with data.open('wb') as f:
        f.write(b'artist,seconds\r\n')
        for i in range(50000):
            f.write(f'artist{i%500:03},2.75\r\n'.encode())
    expected = b'artist,seconds\r\n' + b''.join(
        f'artist{i:03},275.0\r\n'.encode() for i in range(500))
    report('plays', [data], b'', expected)
