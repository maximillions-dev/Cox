"""Linux x86-64 resident-memory sampling, independent of the timed runs."""
import fcntl
import os
import subprocess
import time
from pathlib import Path


def read_rollup(root):
    values = {}
    for line in (root / 'smaps_rollup').read_text().splitlines():
        key, _, rest = line.partition(':')
        if key in ('Rss', 'Pss', 'Private_Dirty', 'Private_Clean'):
            values[key] = int(rest.split()[0])
    return {
        'rss_kib': values['Rss'],
        'pss_kib': values['Pss'],
        'private_kib': values['Private_Dirty'] + values['Private_Clean'],
    }


def snapshot(command, stdin, expected):
    # A full pipe makes even the shortest program observable. Confirm that
    # the process is writing stdout with write(2) or writev(2), then drain
    # the pipe. Sampling before the write also catches the live array when
    # a buffered program frees its allocation before flushing on exit.
    pipe, writer = os.pipe()
    size = fcntl.fcntl(writer, fcntl.F_GETPIPE_SZ)
    if os.write(writer, bytes(size)) != size:
        raise RuntimeError('could not fill the output pipe')
    os.set_blocking(pipe, False)
    process = subprocess.Popen(command, stdin=stdin, stdout=writer, stderr=subprocess.PIPE)
    os.close(writer)
    try:
        root = Path('/proc') / str(process.pid)
        deadline = time.monotonic() + 30
        peak = {}
        first_write = 0
        count = 0
        output = bytearray()
        while True:
            if time.monotonic() >= deadline:
                raise TimeoutError(command)
            if process.poll() is None:
                try:
                    syscall = (root / 'syscall').read_text().split()[:2] if not first_write else []
                    current = read_rollup(root)
                except (FileNotFoundError, ProcessLookupError, KeyError):
                    # The child can exit between poll and smaps_rollup.
                    if not first_write:
                        raise
                else:
                    count += 1
                    if current['rss_kib'] > peak.get('rss_kib', 0):
                        peak = current
                    if syscall in (['1', '0x1'], ['20', '0x1']):
                        first_write = current['rss_kib']
                        if os.read(pipe, size) != bytes(size):
                            raise RuntimeError('unexpected pipe contents')
            elif not first_write:
                raise RuntimeError(f'no stdout write observed for {command}')
            if first_write:
                try:
                    while block := os.read(pipe, 65536):
                        output.extend(block)
                except BlockingIOError:
                    pass
                else:
                    break
            time.sleep(0.00025)
        if process.wait(timeout=5) or output != expected:
            raise RuntimeError((command, process.stderr.read()[:200], output[:80]))
        return dict(peak, write_rss_kib=first_write, samples=count)
    finally:
        os.close(pipe)
        if process.poll() is None:
            process.kill()
            process.wait()
        process.stderr.close()
