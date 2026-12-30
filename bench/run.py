#!/usr/bin/env python3
"""Compare native Cox and Rust programs on Linux x86-64. See docs/results.md."""
import argparse
import csv
import os
import random
import shutil
import statistics
import subprocess
import tempfile
from pathlib import Path

from memory import snapshot

HERE = Path(__file__).resolve().parent
CASES = HERE / 'cases'
ROOT = HERE.parent
METRICS = ['wall_ms', 'user_ms', 'system_ms', 'maxrss_kib', 'minor_faults', 'major_faults']
PROFILE = ['group_pss_kib', 'largest_rss_kib', 'samples', 'processes']
FIELDS = METRICS + ['binary_bytes'] + PROFILE + ['rss_kib', 'pss_kib', 'private_kib', 'write_rss_kib']
KEYS = ['workload', 'tool', 'phase']


def lyrics(delta):
    def stamp(ms):
        ms = max(0, ms + delta)
        return f'[{ms // 60000:02d}:{ms // 1000 % 60:02d}.{ms % 1000:03d}]'

    lines = []
    for i in range(10000):
        if i % 100 == 0:
            lines.append('[ar:Test]')
        else:
            tags = stamp(i * 127)
            if i % 10 == 0:
                tags += stamp(i * 127 + 27)
            lines.append(tags + f'Faixa {i} — São Paulo')
    return ('\n'.join(lines) + '\n').encode()


EXPECTED = {'hello': b'Hello, world!\n', 'loop': b'1943139269\n',
            'array': b'499999500087\n', 'shift': lyrics(-250)}


def installed(name):
    path = shutil.which(os.environ.get(name.upper().replace('-', '_'), name))
    if not path:
        raise SystemExit(f'Missing {name} in PATH')
    return str(Path(path).absolute())


def run_clock(clock, command, cwd, env, stdin, profile=False):
    env = env.copy()
    env.pop('CLOCK_PROFILE', None)
    if profile:
        env['CLOCK_PROFILE'] = '1'
    process = subprocess.run([clock, *command], cwd=cwd, env=env, stdin=stdin,
                             capture_output=True, timeout=120)
    if process.returncode:
        raise RuntimeError((command, process.returncode, process.stderr.decode(errors='replace')[-2000:]))
    if profile:
        line = process.stderr.rsplit(b'\nMEM ', 1)[1].splitlines()[0].split()
        result = dict(zip(PROFILE, map(int, line), strict=True))
    else:
        line = process.stderr.rsplit(b'\nCLOCK ', 1)[1].split()
        result = dict(zip(METRICS, [*map(float, line[:3]), *map(int, line[3:])], strict=True))
    return result, process.stdout


def build(directory, tools, work, name, profile=False):
    with tempfile.TemporaryDirectory(dir=directory) as temporary:
        base = Path(temporary)
        project = base / 'project'
        project.mkdir()
        destination = base / 'program'
        rs = CASES / (work + '.rs')
        env = dict(os.environ, CARGO_NET_OFFLINE='true', XDG_CACHE_HOME=str(base / 'cache'),
                   CARGO_PROFILE_RELEASE_OVERFLOW_CHECKS='true',
                   CARGO_PROFILE_RELEASE_PANIC='abort', CARGO_PROFILE_RELEASE_STRIP='symbols')
        commands = []
        if name in ('cox', 'previous'):
            commands.append([tools[name], 'build', CASES / (work + '.cox'), '-o', destination])
        elif name == 'blood':
            (project / 'package.blood').write_text(
                'Package { name: "bench", version: "0.1.0", entry: "bench.main" }\n')
            shutil.copyfile(CASES / (work + '.blood'), project / 'main.blood')
            for source, target in [('B_HOME', 'HOME'), ('B_LD', 'LD_LIBRARY_PATH'), ('B_PATH', 'PATH')]:
                if source in env:
                    env[target] = env[source] + (':' + env[target] if target == 'PATH' else '')
            commands.append([tools[name], 'build', '--release', '-o', destination])
        elif name == 'rust-script':
            commands.append([tools[name], '--wrapper', '/bin/echo', rs])
        else:
            if name == 'crisp':
                (project / 'src').mkdir()
                shutil.copyfile(CASES / (work + '.crp'), project / 'src/main.crp')
                shutil.copyfile(CASES / 'crisp.toml', project / 'crisp.toml')
                commands.append([tools[name], 'emit', project])
                rs = project / 'target/rust/src/main.rs'
            commands.append([tools['rustc'], '--edition=2021', '--crate-name', 'bench',
                             '-C', 'strip=symbols', '-C', 'opt-level=3', '-C', 'panic=abort',
                             '-C', 'overflow-checks=yes', rs, '-o', destination])
        totals = {}
        for command in commands:
            stage, stdout = run_clock(directory / 'clock', command, project, env,
                                      subprocess.DEVNULL, profile)
            for field, value in stage.items():
                if field in ('maxrss_kib', 'group_pss_kib', 'largest_rss_kib', 'processes'):
                    totals[field] = max(totals.get(field, 0), value)
                else:
                    totals[field] = totals.get(field, 0) + value
        if name == 'rust-script':
            destination = Path(stdout.decode().strip().splitlines()[-1])
        totals['binary_bytes'] = destination.stat().st_size
        shutil.copy2(destination, directory / (work + '-' + name))
        return totals


def execute(directory, work, name, memory=False):
    command = [directory / (work + '-' + name)]
    if work == 'shift':
        command.append('-250')
    with open(directory / 'sample.lrc' if work == 'shift' else os.devnull, 'rb') as stdin:
        if memory:
            return snapshot(command, stdin, EXPECTED[work])
        result, stdout = run_clock(directory / 'clock', command, directory, os.environ, stdin)
    if stdout != EXPECTED[work]:
        raise AssertionError((work, name, stdout[:120]))
    return result


def write_results(dest, rows):
    def save(filename, fields, data):
        with (dest / filename).open('w', newline='') as output:
            writer = csv.DictWriter(output, fieldnames=fields, lineterminator='\n')
            writer.writeheader()
            writer.writerows(data)

    save('raw.csv', KEYS + ['trial'] + FIELDS, rows)
    groups = {}
    for row in rows:
        key = tuple(row[k] for k in KEYS)
        groups.setdefault(key, []).append(row)
    summaries = []
    for key, group in sorted(groups.items()):
        record = dict(zip(KEYS, key))
        record['n'] = len(group)
        for field in FIELDS:
            if field in group[0]:
                record[field] = statistics.median(r[field] for r in group)
        if 'wall_ms' in record:
            times = [r['wall_ms'] for r in group]
            record.update(min_ms=min(times), max_ms=max(times))
        summaries.append(record)
    save('medians.csv', KEYS + ['n'] + FIELDS + ['min_ms', 'max_ms'], summaries)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cox', type=Path, default=ROOT / 'build/release/cox',
                        help='native Cox compiler (defaults to the output of make release)')
    parser.add_argument('--previous', type=Path, help='previous native Cox compiler')
    for name in ('rust-script', 'crisp', 'blood'):
        parser.add_argument('--' + name, action='store_true')
    parser.add_argument('--builds', type=int, default=7)
    parser.add_argument('--runs', type=int, default=15)
    parser.add_argument('--profiles', type=int, default=3)
    parser.add_argument('--dest', type=Path, default=ROOT / 'build/bench')
    args = parser.parse_args()
    if min(args.builds, args.runs, args.profiles) < 1:
        parser.error('all sample counts must be positive')
    if not os.access(args.cox, os.X_OK):
        parser.error(f'cannot execute {args.cox}. Run make release or set --cox')
    if args.previous and not os.access(args.previous, os.X_OK):
        parser.error(f'cannot execute {args.previous}')
    dest = args.dest.resolve()
    dest.mkdir(exist_ok=True, parents=True)
    tools = {'cox': args.cox.resolve(), 'rustc': installed('rustc')}
    if args.previous:
        tools['previous'] = args.previous.resolve()
    for name in ('rust-script', 'crisp', 'blood'):
        if getattr(args, name.replace('-', '_')):
            tools[name] = installed(name)
    cases = [(work, name) for work in EXPECTED for name in tools
             if work != 'shift' or name not in ('blood', 'crisp')]
    cpus = os.sched_getaffinity(0)
    print('Build CPUs', sorted(cpus), 'runtime CPU', min(cpus), flush=True)
    rng = random.Random(8843)
    rows = []
    with tempfile.TemporaryDirectory(dir=dest) as tmp:
        directory = Path(tmp)
        subprocess.run(['cc', '-std=c11', '-Wall', '-O2', HERE / 'clock.c', '-o',
                        directory / 'clock'], check=True)
        (directory / 'sample.lrc').write_bytes(lyrics(0))
        for phase, count in [('warmup', 1), ('build', args.builds), ('profile', args.profiles),
                             ('prime', 1), ('native', args.runs), ('snapshot', args.profiles)]:
            if phase == 'prime':
                os.sched_setaffinity(0, {min(cpus)})
            for trial in range(1, count + 1):
                for work, name in rng.sample(cases, len(cases)):
                    if phase in ('warmup', 'build', 'profile'):
                        values = build(directory, tools, work, name, phase == 'profile')
                        execute(directory, work, name)  # verify every artifact outside build timer
                    else:
                        values = execute(directory, work, name, phase == 'snapshot')
                    if phase not in ('warmup', 'prime'):
                        rows.append(dict(workload=work, tool=name, phase=phase, trial=trial, **values))
                write_results(dest, rows)
                print(phase, trial, '/', count, flush=True)
    os.sched_setaffinity(0, cpus)
    print('All output bytes verified. Results in', dest)


if __name__ == '__main__':
    main()
