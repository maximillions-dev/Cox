#!/usr/bin/env python3
"""Run the C11 embedding test against freshly generated objects on Linux."""
from pathlib import Path
import json
import os
import platform
import shlex
import subprocess
import sys
import tempfile

cox = Path(sys.argv[1] if len(sys.argv) > 1 else './cox').resolve()
root = Path(__file__).resolve().parents[2]
arch = os.environ.get('COX_ARCH', {'aarch64': 'arm64'}.get(platform.machine(), platform.machine()))
cc = shlex.split(os.environ.get('CC','cc'))
flags = shlex.split(os.environ.get('CFLAGS','-O2'))
runner = shlex.split(os.environ.get('COX_RUNNER',''))
with tempfile.TemporaryDirectory() as folder:
    out = Path(folder)
    objs = []
    for src in (root/'tests/bridge/math.cox', root/'compose/engine/tempo.cox'):
        for fn in json.loads(subprocess.check_output([cox,'exports',src]))['functions']:
            name = fn['name']
            obj = out/(name+'.o')
            subprocess.run([cox,'build',src,'--target',arch,'--export',name,'-o',obj], check=True)
            objs.append(obj)
    subprocess.run([*cc,*flags,'-std=c11','-DCOX_EMBED','-pthread','-Isrc',
                    'tests/bridge/host.c','src/runtime.c','src/embed.c',*objs,'-o',out/'host'],
                   cwd=root,check=True)
    subprocess.run([*runner,out/'host'], check=True, timeout=60)
