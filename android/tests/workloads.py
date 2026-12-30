"""Compare program outputs with the exact Android input and output assets."""
from pathlib import Path
import re
import subprocess
import sys

work = Path(sys.argv[1]).resolve()
fixtures = Path(__file__).resolve().parents[1] / "build/assets/fixtures"
commands = [
    ("loop", "loop"), ("loop", "rust", "loop"), ("loop", "cox", "run", "loop.cox"),
    ("array", "array"), ("array", "rust", "array"), ("array", "cox", "run", "array.cox"),
    ("edit", "setlist", "1200", "15"), ("plan", "setlist", "21600", "15"),
    ("shift", "shift", "-250"), ("check", "cox", "check", "setlist.cox"),
]
for name, program, *args in commands:
    result = subprocess.run([work / program, *args], cwd=fixtures,
                            input=(fixtures / (name + ".in")).read_bytes(),
                            capture_output=True, timeout=45)
    assert result.returncode == 0, (name, program, result.stderr)
    assert result.stdout == (fixtures / (name + ".out")).read_bytes(), (name, program)
    assert re.fullmatch(rb"COX_NS=[1-9][0-9]*\n(?:COX_RSS_KIB=[1-9][0-9]*\n)?", result.stderr), result.stderr
    print("passed", name, program, *args)
