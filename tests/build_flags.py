"""Check incremental CLI builds without compiling a second copy of Cox."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile

make = sys.argv[1] if len(sys.argv) > 1 else "make"
root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    for name in ("Makefile", "native.mk"):
        shutil.copy(root / name, work)
    (work / "src").symlink_to(root / "src", target_is_directory=True)
    # Record each compiler invocation in place of writing a real executable.
    (work / "cc.sh").write_text('echo "$@" >> cox\n')
    env = {k: v for k, v in os.environ.items() if k not in ("MAKEFLAGS", "MFLAGS", "MAKEOVERRIDES")}
    options = dict(CC="sh cc.sh", NATIVE="1", CPPFLAGS="", CFLAGS="-O2", LDFLAGS="")

    def build(count, fail=False, **changes):
        options.update(changes)
        args = [f"{name}={value}" for name, value in options.items()]
        result = subprocess.run([make, "-s", "cox", *args], cwd=work, env=env,
                                capture_output=True, timeout=15)
        calls = (work / "cox").read_text().splitlines()
        if bool(result.returncode) != fail or len(calls) != count:
            raise AssertionError((options, count, calls, result))

    build(1)
    build(1)
    build(2, CFLAGS="-O1 -fsanitize=address")
    build(3, CFLAGS="-O2")
    build(4, CPPFLAGS="""-DNAME='"Cox test"'""")
    build(4)
    build(5, LDFLAGS="-s")
    build(6, CC="sh cc.sh other")
    build(7, NATIVE="0")
    build(8, NATIVE="1")
    build(8)
    # A failed command must never become a cache hit on retry.
    build(8, CC="false", fail=True)
    build(8, fail=True)

print("Incremental compiler builds passed")
