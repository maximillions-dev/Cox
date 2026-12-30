#!/usr/bin/env python3
"""Exercise the public CLI, generated machine code, diagnostics and ownership."""
from pathlib import Path
from tempfile import TemporaryDirectory
import argparse
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("compiler", type=Path)
parser.add_argument("--vm-only", action="store_true")
options = parser.parse_args()
cox = options.compiler.resolve()
examples = Path(__file__).resolve().parents[1] / "examples"
checks = 0


def check(cmd, output="", stdin="", error=""):
    global checks
    p = subprocess.run(cmd, input=stdin.encode(), capture_output=True, timeout=15, cwd=root)
    if (p.returncode != int(bool(error)) or p.stdout != output.encode()
            or error.encode() not in p.stderr or (not error and p.stderr)):
        raise AssertionError((cmd, output, error, p.returncode, p.stdout, p.stderr))
    checks += 1


def both(source, output, stdin="", args=(), mode="run", error=""):
    if mode == "run" and not isinstance(source, Path):
        path.write_text(source, encoding="utf-8")
        source = path
    check([cox, mode, source, *args], output, stdin, error)
    if not options.vm_only:
        cmd = [cox, "build"]
        if mode != "run":
            cmd.append("--" + mode)
        check([*cmd, source, "-o", exe])
        check([exe, *args], output, stdin, error)


with TemporaryDirectory() as directory:
    root = Path(directory)
    path, exe = root / "case.cox", root / "program"
    both(examples / "queue.cox", "3m 12s   Domingo na Praia\n4m 8s   Último Ônibus\n2m 54s   Farol\n"
         "3m 47s   Depois da Chuva\n\nTotal   14m 1s\n", (examples / "queue.txt").read_text(encoding="utf-8"))
    both(examples / "tally.cox", "42 seconds\n", "8\n13\nskip\n21\n")
    both(examples / "events.cox", "Playing Farol\nJump to 1500 ms\nPaused\nInvalid command: seek ?\n")
    check([cox, "test", examples / "events.cox"], "test a bad seek stays visible\n1 test passed\n")
    (root / "model.cox").write_text("""
enum Reply { Data([Song]), Empty, Count(int?), Done }
struct Song { name: str, year: int }
""")
    both('''
use "model.cox"
fn first(reply: Reply) -> str {
    let a = match reply {
        Reply.Empty => "none"
        Done => "ok"
        Data(rows) => rows[0].name
        Count(m) => match m { none => "?", some(n) => text(n) }
    }
    return a
}
fn main() {
    var songs = [Song("Live", 2026)]
    let result = Reply.Data(songs)
    songs[0] = Song("Demo", 2011)
    for item in [result, Reply.Done, Reply.Empty, Reply.Count(none), Reply.Count(some(0))] {
        println(first(item))
    }
    println(songs[0].name)
}
''', "Live\nok\nnone\n?\n0\nDemo\n")
    both('''
enum Chain { Link(Node), End }
struct Node { value: int, rest: Chain }
fn count(c: Chain) -> int {
    return match c { Link(node) => node.value + count(node.rest), End => 0 }
}
fn main() {
    var c = Chain.End
    for i in 1..51 { c = Chain.Link(Node(i, c)) }
    println(count(c))
}
''', "1275\n")
    both('''
fn label(s: str) -> str? {
    return match s {
        "skip" => none,
        "ok" => some("yes"),
        _ => some(text(parse_int(s)?)),
    }
}
fn main() {
    let x = "shadow"
    for s in ["skip", "ok", "4", "?"] {
        println(match label(s) { some(x) => x, none => x })
    }
    let results = [for n in ["4","?","0"] => match n {
        "0" => "zero", _ => text(parse_int(n) or continue),
    }]
    println(join(results, ":"))
}
''', "shadow\nyes\n4\nshadow\n4:zero\n")
    both('''
fn subject() -> bool { print("once "); return false }
fn main() {
    match subject() { true => assert(false), false => println("ok") }
    println(match -9223372036854775808 { -9223372036854775808 => "min", _ => "?" })
    println(match "a\\0b" { "a" => 1, "a\\0b" => 2, _ => 3 })
    println(match some(false) { some(_) => "present", none => "absent" })
}
''', "once ok\nmin\n2\npresent\n")
    tags = [f"V{n}" for n in range(63)]
    arms = ", ".join(f"{tag} => {i}" for i, tag in enumerate(tags))
    both("enum E {" + ",".join(tags) + "}\nfn main(){println(match E.V62 {" + arms + "})}", "62\n")
    both("6 * 7;", "42\n", mode="eval")
    both("println(join(args(), \" / \"))", "Cox / São Paulo\n", args=["Cox", "São Paulo"], mode="eval")
    both("flush()", "", mode="eval")
    both('text(nr) + ". " + text((parse_int(trim(it)) or continue) * 2)',
         "1. 6\n3. 14\n", " 3\r\nskip\n7", mode="each")
    both('parse_int(it) or break', "1\n", "1\nbad\n42\n", mode="each")
    both('println(args()[0], it)', "> \n> done\n", "\ndone\n", ["> "], "each")
    both('match it { "stop" => 0, _ => nr }', "", mode="each")
    both("1 / (nr - 2)", "-1\n", "1\n2\n", mode="each", error="division by zero")
    check([cox, "run", "-", "ok"], "ok\n", "fn main(){println(args()[0])}")
    check([cox, "check", "-"], "", "fn greet(){}")
    check([cox, "test", "-"], "test ok\n1 test passed\n", 'test "ok"{assert(true)}')
    check([cox, "eval", "pritnln(42)"], error="Did you mean 'println'?")
    check([cox, "eval", "1; 2"], error="single expression")
    check([cox, "each", "itt"], error="Did you mean 'it'?")
    check([cox, "eval", ""], error="expected an expression")

    bad = [
        ("enum E {}", "at least one variant"),
        ("enum E { R, R }", "duplicate enum variant"),
        ("enum E { _ }", "wildcard"),
        ("enum E {" + ",".join(tags) + ", Oops }", "too many variants"),
        ("fn main(){let total = 1; println(totl)}", "Did you mean 'total'?"),
        ("fn main(){println(match E.A(1) { A(i) => i })}", "missing 'B'"),
        ("fn main(){println(match true { true => 1 })}", "missing 'false'"),
        ("fn main(){println(match some(1) { none => 1 })}", "missing 'some(value)'"),
        ("fn main(){println(match 7 { 7 => 1 })}", "non-exhaustive"),
        ("fn main(){println(match false { _ => 1, true => 2 })}", "unreachable match arm"),
        ("fn main(){println(match E.B { A(_) => 1, E.A(_) => 2, B => 3 })}", "duplicate match"),
        ('fn main(){println(match "a" { "a" => 1, "\\x61" => 2, _ => 3 })}', "duplicate match"),
        ("fn main(){println(match 1 { 0x10 => 1, 16 => 2, _ => 3 })}", "duplicate match"),
        ("fn main(){println(match true { true => 1, false => false })}", "expected int"),
        ("fn main(){let e = E.C}", "unknown variant"),
        ("fn main(){let e = E.B(1)}", "no payload"),
        ('fn main(){let e = E.A("x")}', "expected int"),
        ("fn main(){println(match [1] { _ => 0 })}", "cannot match"),
    ]
    for snippet, message in bad:
        if not snippet.startswith("enum "):
            snippet = "enum E { A(int), B }\n" + snippet
        check([cox, "check", "-"], stdin=snippet, error=message)
print(f"Passed {checks} feature checks")
