#!/usr/bin/env python3
"""Integration tests for the compiler, VM, direct ELF backend, and CLI."""
from pathlib import Path
from tempfile import TemporaryDirectory
import argparse
import os
import struct
import subprocess

options = argparse.ArgumentParser()
options.add_argument("compiler")
options.add_argument("--vm-only", action="store_true")
opt = options.parse_args()
cox = str(Path(opt.compiler).resolve())
root = Path(__file__).resolve().parent.parent
count = 0


def run(command, text=b"", status=0, out=b"", err=b"", env=None):
    global count
    proc = subprocess.run(command, input=text, capture_output=True, timeout=12, env=env)
    if (proc.returncode != status or (out is not None and out != proc.stdout)
            or (err is not None and err != proc.stderr)):
        raise AssertionError(f"{command}\nExpected: {status} {out!r} {err!r}\n"
                             f"Received: {proc.returncode} {proc.stdout!r} {proc.stderr!r}")
    count += 1
    return proc


def check_program(source, out=b"", args=(), status=0, text=b"", err=b""):
    if isinstance(source, Path):
        src = source
    else:
        src = directory / "program.cox"
        src.write_text(source, encoding="utf-8")
    run([cox, "run", src, *args], text, status, out, err)
    if not opt.vm_only:
        exe = directory / "program"
        # Rebuild over previous Cox output with no assembler or linker on PATH.
        run([cox, "build", src, "-o", exe], env=dict(os.environ, PATH=""))
        run([exe, *args], text, status, out, err)


def reject(source, why):
    src = directory / "negative.cox"
    src.write_text(source, encoding="utf-8")
    proc = run([cox, "check", src], status=1, err=None)
    msg = proc.stderr.decode()
    assert why in msg and "^" in msg and str(src) in msg, (source, why, msg)


def programs():
    check_program('''/* outer /* nested */ text */
const LIMIT = 1_000
const MSG = "ok"
const FLAG = true
fn main() -> int {
    assert(0xFA_CE == 64206 && 2 + 3 * 4 == 14)
    assert(FLAG && LIMIT == 1000)
    assert(-7 / 3 == -2 && -7 % 3 == -1)
    assert(!false && true || bomb())
    assert(!(false && bomb()))
    assert(even(14) && !even(15))
    let a = 3
    let b = a
    (b + 1) |> println()
    if a == 3 { let a = 5; print(a) } else { print(0) }
    println(a, " ", MSG)
    return 257
}
fn even(n: int) -> bool { if n == 0 { return true } else { return odd(n-1) } }
fn odd(n: int) -> bool { if n == 0 { return false } return even(n-1) }
fn bomb() -> bool { assert(false); return false }
''', b"4\n53 ok\n", status=1)
    check_program('''fn main() {
    var a = [1, 2]
    let saved = a
    a[0] += 3
    a[1] *= a[0]
    a[0] /= 2
    a[1] %= 5
    a[0] -= 1
    assert(a[0] == 1 && a[1] == 3 && saved[1] == 2)
    var row = Row(["one", "two"], 2)
    let old = row
    row.size += 1
    row.words = push(row.words, "three")
    var joined = row.words
    joined[1] += "!"
    assert(len(old.words) == 2 && old.size == 2)
    assert(row.size == 3 && row.words[1] == "two")
    var grid = repeat(joined, 3)
    grid[0] = push(grid[0], "four")
    assert(len(grid[1]) == 3 && len(grid[0]) == 4)
    let head: [int] = [[1], [2]][0]
    assert(head[0] == 1)
    println(join(grid[0], "-"))
}
struct Row { words: [str], size: int }
''', b"one-two!-three-four\n")
    check_program('''fn main() {
    var xs: [int] = []
    for i in 0..10000 { xs = push(xs, i) }
    var visits = 0
    for i, v in xs {
        if i == 0 { xs[1] = 42 }
        if i == 1 { assert(v == 1) }
        visits += 1
    }
    assert(visits == 10000 && xs[1] == 42)
    var seen = 0
    for a in 0..3 {
        for b in 0..10 {
            if b < 2 { continue }
            if b == 5 { break }
            seen += 1
        }
        while (parse_int("no") or break) > 0 { assert(false) }
    }
    assert(seen == 9)
    for n in 9..3 { assert(false) }
    assert(len(range(-3, 4)) == 7)
    assert(len(range(4, 3)) == 0)
    assert(len([for n in 0..3 if n < 0 => n]) == 0)
}''')
    check_program('''fn main() {
    let empty: int? = none
    let opt: int?? = some(none)
    let vals: [int?] = [none, some(0), some(-9)]
    assert((empty or 42) == 42 && (vals[1] or 7) == 0)
    assert(((opt or some(2)) or 3) == 3)
    assert(((get(vals, 0) or some(1)) or 99) == 99)
    let nums = [for s in ["1","bad","3","4"] => s |> parse_int() or continue]
    let rows = [for i in 0..4 => [for n in nums if n > i => text(n + i)]]
    assert(join(rows[2], ":") == "5:6")
    println("list=" + join([for s in ["3", "x", "4"] => "a" + text(parse_int(s) or break)], ","))
    assert((parse("3,4") or "") == "3:4")
    assert((parse("3,z") or "bad") == "bad")
    assert((some(1) or bomb()) == 1)
    println("never", get(args(), 0) or return)
}
fn bomb() -> int { assert(false); return 0 }
fn parse(s: str) -> str? {
    return some(join([for t in split(s, ",") => text(parse_int(t)?)], ":"))
}''', b"list=a3\n")
    check_program('''struct Node { name: str, prev: Node? }
fn main() {
    var head: Node? = none
    for i in 0..20000 { head = some(Node(text(i), head)) }
    let top = head or return
    assert(top.name == "19999")
    let prev = top.prev or return
    println(prev.name)
}''', b"19998\n")
    check_program(r'''fn main() {
    let s = "a\0b\xff\r\n\"\\\t"
    assert(len(s) == 9 && s[1] == 0 && s[3] == 255)
    assert(slice(s,1,3) == chr(0)+"b")
    assert(join(split(s,""),"") == s)
    assert(len("á") == 2 && trim(" \tOi\n") == "Oi")
    assert(contains("ababa", "bab") && contains("", ""))
    assert(join(split("a::::b::","::"), ",") == "a,,b,")
    assert((parse_int(" 1") or 0) == 0)
    assert((parse_int("+7") or 0) == 7)
    assert((parse_int("9223372036854775808") or 4) == 4)
    let lo = -9223372036854775808
    assert((parse_int(text(lo)) or 0) == lo)
    assert(text(false) == "false" && text("x") == "x")
    println(s)
}''', b'a\x00b\xff\r\n"\\\t\n')
    check_program('''fn main() -> int {
    var a = ["abc"]
    a[0] += (get(a, 2) or return 7)
    return 2
}''', status=7)
    check_program('''fn main() {
    var total = 0
    while true {
        let s = line() or break
        total += parse_int(s) or continue
    }
    println(total)
}''', b"5\n", text=b"2\r\n" + b"x"*8200 + b"\n3")
    check_program('''fn main() {
    var names = ["a"]
    names[0] = ("b" + (get(names, 2) or return))
    assert(false)
}''')
    sample = directory / "data file"
    sample.write_bytes(b"abc\0def")
    check_program(r'''fn main() -> int {
    let file = get(args(), 0) or return 2
    let raw = read(file) or return 3
    assert((read(file + "\0") or "missing") == "missing")
    println(raw)
    return 0
}''', b"abc\0def\n", [sample])
    for token, answer, status in [("2", b"", 2), ("bad", b"n: 0\n", 0)]:
        check_program('fn main() -> int { println("n: ", len([for s in ["bad"] => '
                      'parse_int(s) or return parse_int("' + token + '") or continue])); return 0 }',
                      answer, status=status)
    # Records select the correct owner bit even for the final field.
    fields = [f"n{i}: int" for i in range(62)] + ["label: str"]
    values = ["1"]*62 + ['"old"']
    check_program("struct Wide {" + ",".join(fields) + "}\nfn main() { var x = Wide("
                  + ",".join(values) + '); let y = x; x.label = "new"; println(y.label,x.label) }',
                  b"oldnew\n")


def line_endings():
    # A CR-terminated comment used to silently swallow the next statement.
    check_program("fn main() {\n// total\rprintln(42)\n}", b"42\n")
    for end in ("\n", "\r\n", "\r"):
        source = end.join(["fn main() {", "  // total", "  let n = 42", "  println(n)", "}"])
        check_program(source, b"42\n")
        broken = end.join(["fn main() {", "  /* first", "     second */", "  @", "}"])
        result = run([cox, "check", "-"], text=broken.encode(), status=1, err=None)
        assert result.stderr.startswith(b"<stdin>:4:3: error:"), result.stderr
        assert result.stderr.splitlines()[1:] == [b"    @", b"    ^"], result.stderr
        check_program(source.replace("println(n)", "assert(false)"), status=1,
                      err=b"cox: runtime error at line 4: assertion failed\n")


def faults():
    for statement, why in [
        ("assert(false)", "assertion failed"),
        ("1 / 0", "division by zero"),
        ("1 % 0", "division by zero"),
        ("9223372036854775807 + 1", "integer overflow"),
        ("-9223372036854775808 - 1", "integer overflow"),
        ("-9223372036854775808 % -1", "integer overflow"),
        ("-(-9223372036854775808)", "integer overflow"),
        ('"x"[-1]', "index out of bounds"),
        ("[1][1]", "index out of bounds"),
        ("var xs = [1]; xs[1] = 0", "index out of bounds"),
        ('slice("ab", 2, 1)', "index out of bounds"),
        ("chr(256)", "index out of bounds"),
        ("repeat(1,-1)", "index out of bounds"),
        ("repeat(1,1000000000)", "out of memory"),
        ("main()", "stack overflow"),
    ]:
        check_program("fn main() {\n    " + statement + "\n}", status=1,
                      err=f"cox: runtime error at line 2: {why}\n".encode())


def diagnostics():
    for line, expected in [
        ("let x = 1; x = 2", "immutable"),
        ("var x = 1; x = false", "expected int"),
        ("let x = 3; let x = 1", "duplicate local"),
        ("println(missing)", "unknown variable"),
        ("x = 1", "unknown local"),
        ("let some_number: Unknown = none", "cannot infer"),
        ("print(unknown())", "unknown function"),
        ('1 + "x"', "expected int"),
        ("if 1 {}", "expected bool"),
        ("let a = []", "cannot infer"),
        ("[1, true]", "expected int"),
        ("[for i in 0..4 => println(i)]", "no value"),
        ("let a = none", "cannot infer"),
        ("1 or 0", "optional"),
        ('parse_int("2")?', "optional return type"),
        ("let x = println()", "no value"),
        ("true * false", "does not accept"),
        ("println([1,2])", "cannot print"),
        ("false || 1", "expected bool"),
        ("args(1)", "expects 0"),
        ("get([1])", "expects 2"),
        ("get(2,1)", "must be a list"),
        ("push([1], true)", "expected int"),
        ("break", "outside a loop"),
        ("continue", "outside a loop"),
        ('let x = parse_int("4") or return -1', "unit function returns no value"),
        ("return; print(1)", "unreachable"),
        ("1 2", "newline"),
        ("for x in 4 {}", "expected a list"),
        ("1_2_", "expected a digit"),
        ("0xzz", "invalid base-16"),
        ("9223372036854775808", "64-bit"),
        (r'"\q"', "unknown escape"),
        ('"unterminated', "unterminated"),
        ("/* never", "unterminated"),
        ("@", "unexpected character"),
        ("(" * 240 + "1" + ")" * 240, "nesting limit"),
    ]:
        reject("fn main() {\n" + line + "\n}", expected)
    for code, expected in [
        ("fn f(a: Imaginary) {}", "unknown type"),
        ("fn f() -> int { if true { return 1 } }", "every path"),
        ("fn main(x: int) {}", "expected fn main"),
        ("fn f() {} fn f() {}", "already defined"),
        ("fn len() {}", "already defined"),
        ("fn f(x: int, x: int) {}", "duplicate name"),
        ("struct Foo { a: int } fn f(){ Foo(1).b }", "no field"),
        ("fn main(){", "closing"),
        ('use "absent.cox"', "cannot open"),
    ]:
        reject(code, expected)


def cli():
    # A UTF-8 signature belongs to the source, not to column one or to
    # the program's data. Check each source independently, including imports.
    bom = b"\xef\xbb\xbf"
    (directory / "marked.cox").write_bytes(bom + b'fn answer() -> int { return 42 }\r\n')
    check_program('\ufeffuse "marked.cox"\r\nfn main() { println("\ufeff", answer()) }',
                  bom + b"42\n")
    run([cox, "run", "-"], text=bom + b"fn main() { println(42) }", out=b"42\n")
    error = run([cox, "check", "-"], text=b"@", status=1, err=None).stderr
    run([cox, "check", "-"], text=bom + b"@", status=1, err=error)
    for prefix in (bom[:1], bom[:2], bom + bom, b" " + bom):
        run([cox, "check", "-"], text=prefix + b"fn main() {}", status=1, err=None)

    start = directory / "starter.cox"
    run([cox, "new", start])
    original = start.read_bytes()
    run([cox, "new", start], status=1, err=None)
    assert start.read_bytes() == original
    check_program(start, b"Hello, Motion!\n", ["Motion"])
    run([cox, "test", start], out=b"test greeting\n1 test passed\n")
    dump = run([cox, "ir", start], out=None).stdout
    assert b"call" in dump and b"greeting" in dump and b"[entry]" in dump
    # Redirect stdout to a read-only descriptor. Even a small buffered write
    # must fail the command, otherwise build tools may accept truncated JSON.
    with start.open("rb") as unwritable:
        for args in (["exports", start], ["ir", start], ["std"], ["--version"]):
            failed = subprocess.run([cox, *args], stdout=unwritable, stderr=subprocess.PIPE,
                                    timeout=10)
            assert failed.returncode == 1 and b"standard output" in failed.stderr, (args, failed)
    assert start.read_bytes() == original
    lib = directory / "module.cox"
    lib.write_text('use "module.cox"\nfn answer() -> int { return 42 }')
    run([cox, "check", lib])
    run([cox, "run", lib], status=1, err=None)
    check_program('use "module.cox"\nuse "./module.cox"\nfn main() { println(answer()) }', b"42\n")
    broken = directory / "broken.cox"
    broken.write_text('test "broken" { assert(false) }')
    run([cox, "test", broken], status=1, out=b"test broken\n",
        err=b"cox: runtime error at line 1: assertion failed\n")
    run([cox, "unknown", start], status=2, err=None)
    image = directory / "image"
    if opt.vm_only:
        run([cox, "build", start, "-o", image], status=2, err=None)
        return
    image.write_bytes(b"unrelated")
    image.chmod(0o755)
    for dest in [start, image]:
        run([cox, "build", start, "-o", dest], status=1, err=None)
    assert image.read_bytes() == b"unrelated" and start.read_bytes() == original
    image.unlink()
    run([cox, "build", start, "-o", image])
    data = image.read_bytes()
    run([cox, "build", start, "-o", image])
    assert data == image.read_bytes()
    assert data[:4] == b"\x7fELF" and data[232:240] == b"COX-ELF1"
    assert b"Hello, Cox!" not in data  # literal only referenced by test
    phoff, = struct.unpack_from("<Q", data, 32)
    entries = [struct.unpack_from("<II", data, phoff + 56*j) for j in range(3)]
    assert entries == [(1, 5), (1, 6), (0x6474e551, 6)]  # RX, RW, stack
    broken.write_text("fn main() { invalid }")
    run([cox, "build", broken, "-o", image], status=1, err=None)
    assert image.read_bytes() == data


def examples():
    e = root / "examples"
    check_program(e/"hello.cox", b"Hello, world!\n")
    check_program(e/"sum.cox", b"6\n", ["1", "bad", " 2 ", "3"])
    check_program(e/"sieve.cox", b"2 3 5 7 11 13 17 19 23 29\n", ["30"])
    check_program(e/"keep.cox", b"2: error here\n", ["error"], text=b"ok\nerror here\n")
    check_program(e/"shift.cox", b"[ti:Soundcheck]\n[00:00.000]One\n[00:04.250][00:06.250]Two\n"
                  b"[00:59.750]Three\n", ["-250"], text=(e/"sample.lrc").read_bytes())
    check_program(e/"playlist.cox", ("1. Domingo na Praia  3:12\n2. Último Ônibus  4:08\n"
                  "3. Farol  2:54\n4. Depois da Chuva  3:47\nTotal for 4 tracks: 14:01\n").encode(),
                  [e/"playlist.txt"])
    check_program(e/"life.cox", b"Generation 0\n.#......\n..#.....\n###.....\n" + b"........\n"*5
                  + b"Generation 16\n" + b"........\n"*4 + b".....#..\n......#.\n....###.\n........\n")
    for name, n in [("shift", 3), ("playlist", 2)]:
        result = run([cox, "test", e/(name+".cox")], out=None)
        assert result.stdout.endswith(f"{n} tests passed\n".encode())


with TemporaryDirectory(prefix="cox tests ") as tmp:
    directory = Path(tmp)
    programs()
    line_endings()
    faults()
    diagnostics()
    cli()
    examples()
print(f"{count} integration checks passed ({'VM' if opt.vm_only else 'VM + native'})")
