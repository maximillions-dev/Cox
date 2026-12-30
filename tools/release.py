#!/usr/bin/env python3
"""Create versioned release archives from a clean, committed source tree."""
import argparse
import gzip
import hashlib
import io
import os
from pathlib import Path
import re
import subprocess
import tarfile
import tempfile
import zipfile

root = Path(__file__).resolve().parents[1]
os.chdir(root)
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--arm64', action='store_true', help='also cross-compile the ARM64 compiler with Zig')
parser.add_argument('--bundle', action='store_true', help='include main and its version tags for git clone')
args = parser.parse_args()
version = re.search(r'#define VERSION "(.+?)"', Path("src/main.c").read_text()).group(1)
name = f"cox-{version}"
dest = root / "build" / "dist"
dest.mkdir(parents=True, exist_ok=True)


def git(*cmd):
    return subprocess.check_output(['git', *cmd])


if git("status", "--porcelain"):
    raise SystemExit("Commit changes before packaging. Archives are built from HEAD.")
if args.bundle:
    for ref in ("main", f"v{version}"):
        if git("rev-parse", ref + "^{commit}") != git("rev-parse", "HEAD"):
            raise SystemExit("A repository bundle needs main and the version tag at HEAD.")

epoch = int(git('log', '-1', '--format=%ct'))


def archive(filename, extra):
    with (work / filename).open("wb") as raw:
        with gzip.GzipFile(filename="", fileobj=raw, mode="wb", mtime=epoch, compresslevel=9) as zipped:
            with tarfile.open(fileobj=zipped, mode="w") as tar:
                for path in sorted(sources.keys() | extra.keys()):
                    data = extra[path].read_bytes() if path in extra else sources[path]
                    metadata = tarfile.TarInfo(f"{name}/{path}")
                    metadata.size = len(data)
                    metadata.mode = 0o755 if path == "cox" or path in executable else 0o644
                    metadata.mtime = epoch
                    tar.addfile(metadata, io.BytesIO(data))


with tempfile.TemporaryDirectory(dir=dest) as tmp:
    work = Path(tmp)
    source_zip = work / f"{name}-source.zip"
    git("archive", "--format=zip", f"--prefix={name}/", "-o", str(source_zip), "HEAD")
    executable = set()
    sources = {}
    with zipfile.ZipFile(source_zip) as z:
        for entry in z.infolist():
            if entry.is_dir():
                continue
            path = entry.filename[len(name)+1:]
            sources[path] = z.read(entry)
            if (entry.external_attr >> 16) & 0o111:
                executable.add(path)
        z.extractall(work)
    checkout = work / name
    for path in executable:
        (checkout / path).chmod(0o755)
    subprocess.run(["make", "NATIVE=1", "release"], cwd=checkout, check=True)
    cli = checkout / "build/release/cox"
    assert subprocess.check_output([cli, "eval", "6*7"]) == b"42\n"
    assert subprocess.check_output([cli, "--version"]).decode().strip() == f"cox {version} (vm + linux-x86_64 + linux-arm64)"
    archive(f"{name}-linux-x86_64.tar.gz", {"cox": cli})
    if args.arm64:
        subprocess.run(["sh", "tools/arm.sh"], cwd=checkout, check=True)
        arm = checkout / "build/arm64"
        archive(f"{name}-linux-arm64.tar.gz", {"cox":arm / "cox",
                "THIRD_PARTY_NOTICES.txt":arm / "THIRD_PARTY_NOTICES.txt"})
    if args.bundle:
        bundle = str(work / f"{name}.bundle")
        git("bundle", "create", bundle, "HEAD", "refs/heads/main", "--tags")
        git("bundle", "verify", bundle)
    (work / "Cox-Playground.html").write_bytes(sources["playground.html"])
    files = sorted(p for p in work.iterdir() if p.is_file())
    hashes = "".join(f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n" for p in files)
    manifest = work / f"{name}-SHA256SUMS.txt"
    manifest.write_text(hashes, encoding="ascii")
    for path in files + [manifest]:
        path.replace(dest / path.name)
    print(f"Wrote {dest}\n{hashes}", end="")
