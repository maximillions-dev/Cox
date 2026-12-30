#!/usr/bin/env python3
"""Assemble the playground without npm packages or a network connection."""
import argparse
import base64
import json
import re
from pathlib import Path

root = Path(__file__).resolve().parents[1]
web = root / "web"
examples = root / "examples"
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--check", action="store_true", help="compare without changing the checked-in page")
parser.add_argument("engine", type=Path, nargs="?", default=root / "build/web/engine.js")
options = parser.parse_args()


def read(path):
    return path.read_text(encoding="utf-8")


def literal(value):
    return json.dumps(value, ensure_ascii=True, separators=(",", ":")).replace("<", "\\u003c")


def program(name, stdin="", args=""):
    src = read(examples / name)
    # Keep every downloadable example a single, runnable file.
    if 'use "lib/clock.cox"' in src:
        src = src.replace('use "lib/clock.cox"\n', "") + "\n" + read(examples / "lib/clock.cox")
    return dict(name=name, source=src, stdin=stdin, args=args, mode="run")


tempo = """// Try another tap interval or select Exports to see the Kotlin interface.
fn main() {
    let beat = tap(1500, 1000, 90, "")
    let delay = delays(beat.bpm, 0)
    println(text(beat.bpm) + " BPM")
    println("Quarter note  " + delay.quarter + " ms")
    println("Eighth note   " + delay.eighth + " ms")
}

""" + read(root / "compose/engine/tempo.cox")

samples = [
    program("queue.cox", read(examples / "queue.txt")),
    program("events.cox"),
    program("plays.cox"),
    program("count.cox", "Bass drum bass\nSnare drum\nBass\n"),
    dict(name="tempo.cox", source=tempo, stdin="", args="", mode="run"),
    program("tally.cox", "8\n13\nskip\n21\n"),
    program("shift.cox", read(examples / "sample.lrc"), "-250"),
    program("life.cox"),
    program("sieve.cox", args="70"),
    program("sum.cox", args="10 oops 32"),
    program("hello.cox", args="Motion"),
    dict(name="Line filter", source='text(nr) + ". " + text((parse_int(trim(it)) or continue) * 2)',
         stdin="12\nskip\n 8\n21\n", args="", mode="each"),
    dict(name="Expression", source='join([for n in 1..6 => text(n * n)], ", ")',
         stdin="", args="", mode="eval"),
]
version = re.search(r'#define VERSION "(.+?)"', read(root / "src/main.c")).group(1)
svg = read(web / "mark.svg")
values = {
    "LOGO": svg,
    "ICON": base64.b64encode(svg.encode()).decode("ascii"),
    "VERSION": version,
    "STYLE": read(web / "style.css"),
    "SCRIPT": read(web / "app.js"),
    "SAMPLES": literal(samples),
    "ENGINE": literal(read(options.engine)),
}
page = re.sub(r"@@([A-Z]+)@@", lambda m: values[m.group(1)], read(web / "template.html"))
assert "@@" not in page
target = root / "playground.html"
if options.check:
    if not target.exists() or target.read_bytes() != page.encode("utf-8"):
        parser.exit(1, "playground.html differs from the build. Run make playground with WASI SDK 35.\n")
    print("Offline playground matches the current compiler, examples and UI")
else:
    target.write_bytes(page.encode("utf-8"))
    print(f"Wrote {target.name} ({target.stat().st_size:,} bytes)")
