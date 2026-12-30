#!/usr/bin/env python3
"""Check cross-compilation, deterministic ELF objects and host linking."""
from pathlib import Path
import os
import shlex
import struct
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
cox = Path(sys.argv[1]).resolve()
source = root / "examples" / "hello.cox"
cc = shlex.split(os.environ.get('CC', 'cc'))


def build(*args, expected=0):
    # No host utilities should be involved in producing either target.
    p = subprocess.run([cox, 'build', *args], capture_output=True,
                       env=dict(os.environ, PATH='/nonexistent'), timeout=15)
    assert p.returncode == expected, (args, p.returncode, p.stderr)


with tempfile.TemporaryDirectory() as directory:
    d = Path(directory)
    for arch, machine in [('arm64', 183), ('x86_64', 62)]:
        for mode, kind, signature in [((), 3, b'COX-ELF1'), (('--object',), 1, b'COX-OBJ1')]:
            output = d / (arch + ('.o' if mode else '.out'))
            build('--target', arch, source, *mode, '-o', output)
            raw = output.read_bytes()
            assert raw[:6] == b'\x7fELF\x02\x01'
            assert struct.unpack_from('<HH', raw, 16) == (kind, machine)
            assert raw[232:240] == signature
            assert bool(output.stat().st_mode & 0o111) == (kind == 3)
            build(*mode, '-o', output, source, '--target', arch)
            assert output.read_bytes() == raw
            if mode:
                assert b'cox_entry\0' in raw and b'cx_op\0' in raw
                assert b'vm_run\0' not in raw
                assert output.stat().st_size < (d/(arch+'.out')).stat().st_size
    obj = d / 'native.o'
    obj.write_bytes(b'unrelated')
    build('--object', source, '-o', obj, expected=1)
    build('--target', 'imaginary', source, '-o', obj, expected=2)
    build('--target', 'arm64', '--target', 'x86_64', source, '-o', obj, expected=2)
    build('--object', source, expected=2)
    assert obj.read_bytes() == b'unrelated'
    obj.unlink()

    for args, argv, stdin, expected in [
        ([source], ['Motion'], b'', b'Hello, Motion!\n'),
        (['--eval', '6 * 7'], [], b'', b'42\n'),
        (['--each', '(parse_int(it) or continue) * 2'], [], b'3\nx\n21\n', b'6\n42\n'),
        ([root/'examples'/'shift.cox'], ['-250'], b'[00:00.999]M\n', b'[00:00.749]M\n'),
    ]:
        build(*args, '--object', '-o', obj)
        subprocess.run([*cc, '-std=c11', root/'src/entry.c',root/'src/runtime.c',
                        obj, '-o', d/'linked'], timeout=60, check=True)
        out = subprocess.run([d/'linked', *argv], input=stdin, capture_output=True, timeout=5)
        assert (out.returncode, out.stdout, out.stderr) == (0, expected, b''), out

print('Both ELF targets, object relocations, overwrite protection and four linked host programs passed')
