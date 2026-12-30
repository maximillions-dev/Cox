#!/usr/bin/env python3
"""Compile every complete Cox sample, compare VM and native, check local links."""
import argparse
import re
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

parser = argparse.ArgumentParser()
parser.add_argument('compiler', type=Path)
parser.add_argument('--vm-only', action='store_true')
options = parser.parse_args()
compiler = options.compiler.resolve()
root = Path(__file__).resolve().parents[1]
documents = sorted(root.glob("*.md"))
for folder in ("docs", "web", "editors", "examples", "android", "compose"):
    documents.extend(sorted((root / folder).rglob("*.md")))


def run(argv):
    proc = subprocess.run(argv, input=b"", capture_output=True, timeout=10)
    if proc.returncode != 0:
        raise AssertionError((argv, proc.returncode, proc.stderr))
    return proc.stdout, proc.stderr


snippets = links = 0
with TemporaryDirectory() as directory:
    temp = Path(directory)
    for filename in documents:
        md = filename.read_text(encoding="utf-8")
        for link in re.findall(r'\]\(([^#)\s]+)(?:#[^)]*)?\)', md):
            if '://' in link or link.startswith("mailto:"):
                continue
            if not (filename.parent / link).exists():
                raise ValueError(f"{filename} links to missing {link}")
            links += 1
        for match in re.finditer(r'^```cox\n(.*?)^```', md, re.S | re.M):
            snippets += 1
            source = match.group(1)
            path = temp / f"{filename.stem}-{snippets}.cox"
            path.write_text(source, encoding="utf-8")
            try:
                run([compiler, "check", path])
                if 'test "' in source:
                    run([compiler, "test", path])
                if "fn main(" in source:
                    args = ["12:30", "10", "oops", "32"]
                    expected = run([compiler, "run", path, *args])
                    if not options.vm_only:
                        binary = path.with_suffix("")
                        run([compiler, "build", path, "-o", binary])
                        assert expected == run([binary, *args])
            except Exception:
                print(f"Failed in {filename}\n{source}")
                raise
print(f"{snippets} documentation examples and {links} local links passed")
