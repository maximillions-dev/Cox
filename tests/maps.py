#!/usr/bin/env python3
"""Check ordered maps against Python dictionaries on the VM and both Linux targets."""
import argparse
from pathlib import Path
import random
import subprocess
from tempfile import TemporaryDirectory


BASIC = r'''
fn key() -> str { print("K"); return "a" }
fn key_or_exit(k: str?) {
    let tmp = {k or return: 1}
    assert(tmp["ok"] == 1)
}
fn demand(m: map[int], k: str) -> int? { return some(get(m, k)? + 1) }
fn main() {
    key_or_exit(none)
    key_or_exit(some("ok"))
    var m: map[int] = {}
    assert(len(m) == 0 && len(keys(m)) == 0 && len(values(m)) == 0)
    m = {"a": 4, "b": 2, "a": 7}
    m[key()] += 5
    assert(m["a"] == 12 && len(m) == 2 && join(keys(m), ",") == "a,b")
    assert((demand(m, "a") or 0) == 13 && (demand(m, "c") or 0) == 0)
    m = remove(m, "c")
    m = remove(m, "a")
    m["a"] = 0
    assert(join(keys(m), ",") == "b,a" && (get(m, "a") or -1) == 0)
    let flags = {"": false, "a\0b": true, "a": false, "❄": true, "\xff": true}
    assert(len(flags) == 5 && has(flags, "") && !flags[""] && !flags["a"])
    assert(flags["a\0b"] && flags["❄"] && flags["\xff"] && !has(flags, "a\0"))
    var weights = {"a": 2.5}
    weights["a"] *= 0.5
    assert(weights["a"] == 1.25)
}
'''

SNAPSHOTS = r'''
struct Song { title: str, tags: [str] }
fn main() {
    var tracks = {"a": Song("Luz", ["live"]), "b": Song("Sol", [])}
    let before = tracks
    var names = keys(tracks)
    var rows = values(tracks)
    var item = tracks["a"]
    item.title += "!"
    tracks["a"] = item
    tracks["c"] = item
    assert(rows[0].title == "Luz" && len(names) == 2)
    names[0] = "x"
    rows[0] = rows[1]
    assert(has(before, "a") && before["a"].title == "Luz")
    assert(tracks["a"].title == "Luz!" && !has(tracks, "x"))
    var table: map[map[Song]] = {"new": tracks, "old": before}
    tracks = remove(tracks, "a")
    assert(table["new"]["a"].tags[0] == "live")
    var dict = {"a": "1", "b": "2", "c": "3"}
    let order = [for k in dict => k]
    for k, v in dict {
        print(k, v)
        dict["b"] = "edited"
        dict = remove(dict, k)
        dict["extra"] = "!"
    }
    assert(join(order, "") == "abc")
    assert(join([for k,v in dict if v != "!" => k + v], "") == "bedited")
    var optional: map[str?] = {"a": none, "b": some("x"), "c": none}
    optional = remove(optional, "a")
    assert(len(values(optional)) == 2 && has(optional, "c"))
    let known = get(optional, "c") or some("absent")
    assert((known or "present") == "present")
}
'''

# Churn through growth, deletion and compaction. Match order as well as values.
TRACE = r'''
fn main() {
    var m: map[int] = {}
    while true {
        let parts = split(line() or break, ":")
        let k = parts[0]
        if parts[1] == "-" { m = remove(m, k) }
        else { m[k] = (get(m, k) or 0) + (parse_int(parts[1]) or continue) }
        println(len(m), ":", get(m, k) or -1, ":", has(m, k))
    }
    for k,v in m { println(k, ":", v) }
}
'''


def trace():
    rng = random.Random(4217)
    commands, expected, model = [], [], {}

    def edit(k, n):
        if n is None:
            model.pop(k, None)
        else:
            model[k] = model.get(k, 0) + n
        commands.append(f"{k}:{'-' if n is None else n}\n")
        expected.append(f"{len(model)}:{model.get(k, -1)}:{str(k in model).lower()}\n")

    for k in range(4096):
        edit(k, k)
    for k in range(4096):
        edit(k, None)
    for _ in range(12000):
        edit(rng.randrange(512), rng.choice([None, None, 0, -1, 9, 15]))
    expected.extend(f"{k}:{v}\n" for k, v in model.items())
    return "".join(commands), "".join(expected)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler")
    parser.add_argument("--vm-only", action="store_true")
    parser.add_argument("--arm64", action="store_true")
    parser.add_argument("--qemu", help="optional qemu-aarch64 runner for --arm64")
    args = parser.parse_args()
    target = ["--target", "arm64"] if args.arm64 else []
    runner = [args.qemu] if args.qemu else []
    with TemporaryDirectory() as folder:
        src = Path(folder) / "maps.cox"
        exe = Path(folder) / "maps"

        def check(code, out="", data="", err=""):
            src.write_text(code, encoding="utf-8")
            commands = [[args.compiler, "run", src]]
            if not args.vm_only:
                subprocess.run([args.compiler, "build", *target, src, "-o", exe], check=True, timeout=10)
                commands.append([*runner, exe])
            for cmd in commands:
                p = subprocess.run(cmd, input=data.encode(), capture_output=True, timeout=30)
                if (p.returncode, p.stdout, p.stderr) != (int(bool(err)), out.encode(), err.encode()):
                    raise AssertionError((cmd, p.returncode, p.stdout[:120], p.stderr[:500]))

        check(BASIC, "K")
        check(SNAPSHOTS, "a1b2c3")
        data, output = trace()
        check(TRACE, output, data)
        for expr in ['println(m["missing"])', 'm["missing"] += 1']:
            check('fn main() {\n    var m = {"a": 1}\n    ' + expr + '\n}',
                  err="cox: runtime error at line 3: missing map key\n")
        for statement, error in [
            ('let m = {}', 'cannot infer'),
            ('let m = {1: "bad"}', 'expected str, found int'),
            ('let m = {"a": 1, "b": false}', 'expected int, found bool'),
            ('let m = {"a": 1}; m["a"] = 2', 'immutable'),
            ('var m: map[int] = {}; m[0] = 2', 'expected str, found int'),
            ('var m: map[int] = {}; m["x"] = "bad"', 'expected int, found str'),
            ('println(has([1], "a"))', 'first argument must be a map'),
        ]:
            src.write_text('fn main() { ' + statement + ' }', encoding="utf-8")
            p = subprocess.run([args.compiler, "check", src], capture_output=True, timeout=10)
            if p.returncode != 1 or error.encode() not in p.stderr:
                raise AssertionError((statement, p.returncode, p.stderr[:500]))
    print("Maps passed snapshots, missing keys, type checks and 20192 edits against Python")


if __name__ == "__main__":
    main()
