#!/usr/bin/env python3
"""Check the standard library, its CLI examples and matching VM/native behavior."""
import argparse
import ast
from pathlib import Path
import random
import re
import subprocess
from tempfile import TemporaryDirectory

from generative import literal, run


# Hand-checked answers to the public examples. Every addition to the registry
# needs a result here so a broken example can't silently become a passing test.
ANSWERS = {
    "math.abs": 7, "math.min": 4, "math.max": 3.5, "math.clamp": 100,
    "math.floor": -2.0, "math.ceil": -1.0, "math.round": -3.0,
    "math.sqrt": 1.5, "math.pow": 0.125,
    "stats.sum": 12, "stats.mean": 7 / 3, "stats.median": 2.0,
    "lists.first": 1, "lists.last": 3, "lists.reverse": "b,a", "lists.sorted": "a,b",
    "lists.slice": 5, "lists.concat": 3,
    "strings.upper": "MIX", "strings.lower": "bpm", "strings.starts_with": "true",
    "strings.ends_with": "true", "strings.find": 3, "strings.replace": "a/b/c",
    "strings.words": "a,b", "strings.lines": 2,
    "utf8.valid": "false", "utf8.len": 4, "utf8.chars": "音/a",
    "path.name": "take.wav", "path.parent": "music", "path.extension": "wav",
    "path.join": "music/take.wav",
}


def declarations():
    source = Path(__file__).resolve().parents[1] / "src/standard.def"
    registry = {}
    for line in source.read_text(encoding="utf-8").splitlines():
        if not line.startswith("COX_STD("):
            continue
        _, ns, name, arity, tail = line[:-1].split(",", 4)
        key = ns.strip() + "." + name.strip()
        signature, example = ast.literal_eval(tail.strip())
        if key in registry or key + "(" not in example or int(arity) != signature.count(":"):
            raise AssertionError(line)
        registry[key] = (signature, example)
    if registry.keys() != ANSWERS.keys():
        raise AssertionError(f"Missing example or answer: {registry.keys() ^ ANSWERS.keys()}")
    return registry


def check_help(cox, registry):
    namespaces = sorted({name.split(".")[0] for name in registry})
    for query in ["", *namespaces, *registry]:
        command = [cox, "std"] + ([query] if query else [])
        result = subprocess.run(command, capture_output=True, timeout=10, check=True)
        output = result.stdout.decode()
        expected = [key for key in registry if not query or key == query or key.startswith(query + ".")]
        signatures = re.findall(r"^\w+\.\w+\(.+$", output, re.M)
        examples = re.findall(r"^    cox eval '(.+)'$", output, re.M)
        if (result.stderr or signatures != [key + registry[key][0] for key in expected]
                or examples != ([registry[key][1] for key in expected] if query else [])):
            raise AssertionError((command, output, expected, result.stderr))
    for name, (_, expression) in registry.items():
        run([cox, "eval", expression], (0, f"{ANSWERS[name]}\n".encode(), b""))
    # These sections describe built-ins or a source module outside standard.def.
    for query, marker, answer in [
        ("maps", "keys(m)", b"3\n"), ("io", "read(path)", b"hello\n"),
        ("convert", "parse_float(s)", b"1.25\n"), ("csv", 'use "std/csv"', None),
    ]:
        output = subprocess.check_output([cox, "std", query], timeout=10).decode()
        examples = re.findall(r"^    cox eval '(.+)'$", output, re.M)
        if marker not in output or len(examples) != int(answer is not None):
            raise AssertionError((query, output))
        if examples:
            run([cox, "eval", examples[0]], (0, answer, b""))
    for bad in ("not_a_module", "lists.frist", "math.abs.extra"):
        result = subprocess.run([cox, "std", bad], capture_output=True, timeout=10)
        if result.returncode not in (1, 2) or result.stdout or not result.stderr:
            raise AssertionError((bad, result))


CONTRACTS = r'''
fn main() {
    assert(math.abs(-3.25) == 3.25 && math.abs(0) == 0)
    assert(text(math.abs(-0.0)) == "0.0" && text(math.ceil(-0.5)) == "-0.0")
    assert(math.max(-5, -1) == -1 && math.min(2.0, -0.5) == -0.5)
    assert(math.clamp(1.0, 1.25, 2.0) == 1.25 && math.clamp(4, 4, 4) == 4)
    assert(math.floor(-0.25) == -1.0 && math.ceil(0.25) == 1.0)
    assert(math.round(0.5) == 1.0 && math.round(-0.5) == -1.0)
    assert(math.round(0.49999999999999994) == 0.0)
    assert(math.round(-1.49) == -1.0 && math.round(1.5) == 2.0)
    assert(math.sqrt(0.0) == 0.0 && math.sqrt(0.0625) == 0.25)
    assert(math.abs(math.sqrt(2.0) - 1.4142135623730951) <= 3e-16)
    assert(math.pow(-2.0, 3) == -8.0 && math.pow(-2.0, -2) == 0.25)
    assert(math.pow(-1.0, -9223372036854775808) == 1.0)
    assert(math.pow(2.0, -1074) == 5e-324)
    assert(math.pow(2.0, 0) == 1.0)
    let empty: [int] = []
    let blank: [float] = []
    assert(stats.sum(empty) == 0 && stats.sum(blank) == 0.0)
    assert((stats.mean(blank) or 9.0) == 9.0 && (stats.median(empty) or 7.0) == 7.0)
    assert((lists.first(empty) or 9) == 9 && (lists.last(blank) or -9.0) == -9.0)
    assert(len(lists.sorted(blank)) == 0 && len(lists.reverse(empty)) == 0)
    let numbers = [5.0, -3.25, 9.5, 1.0]
    assert(stats.sum(numbers) == 12.25)
    assert(stats.sum([1e16, 1.0, -1e16]) == 1.0)
    assert((stats.mean([1e308, 1e308]) or 0.0) == 1e308)
    assert((stats.median([1e308, 1e308]) or 0.0) == 1e308)
    // Keep common integer sums exact until the final binary64 division.
    assert((stats.mean([5, 0, 0]) or 0.0) == 1.6666666666666667)
    assert((stats.mean([3, -1, -1]) or 0.0) == 0.3333333333333333)
    // Adjacent magnitudes collapse to equal doubles if converted too early.
    let low = -9223372036854775808
    let high = 9223372036854775807
    assert((stats.mean([low, high]) or 0.0) == -0.5)
    assert((stats.median([high, low]) or 0.0) == -0.5)
    assert((stats.mean([low, high, low, high, 3]) or 0.0) == 0.2)
    assert((stats.mean([high, high, high]) or 0.0) == float(high))
    assert((stats.median([low, low]) or 0.0) == float(low))
    assert((stats.mean(numbers) or 0.0) == 3.0625)
    assert((stats.median(numbers) or 0.0) == 3.0)
    assert((stats.median([9, 1, 3, 2]) or 0.0) == 2.5)
    assert(numbers[0] == 5.0 && lists.sorted(numbers)[0] == -3.25)
    let source = ["z", "a", "b", "b"]
    var ordered = lists.sorted(source)
    var flipped = lists.reverse(source)
    var piece = lists.slice(source, 1, 3)
    assert(join(ordered, "") == "abbz" && join(flipped, "") == "bbaz")
    assert(join(piece, "") == "ab" && len(lists.slice(piece, 2, 2)) == 0)
    var both = lists.concat(source, source)
    ordered[0] = "new"
    flipped[1] = "new"
    piece[0] = "new"
    both[4] = "new"
    assert(join(source, "") == "zabb" && both[0] == "z")
    let joined: [str] = lists.concat([], [])
    assert(len(joined) == 0)
    assert(join(lists.sorted(["\xff","a\0","a","\x80","A",""]), "|") == "|A|a|a\0|\x80|\xff")
    let refs = [{"key": "first"}, {"key": "second"}]
    var current = lists.first(lists.reverse(refs)) or {"key": ""}
    assert(current["key"] == "second")
    current["key"] = "changed"
    assert(refs[1]["key"] == "second")
    assert(strings.upper("aZé\0\xfe") == "AZé\0\xfe" && strings.lower("AbÉ") == "abÉ")
    assert(strings.starts_with("", "") && strings.ends_with("text", ""))
    assert(!strings.ends_with("a","aa") && !strings.starts_with("","a"))
    assert((strings.find("éaé", "a") or -1) == 2 && (strings.find("x", "") or -1) == 0)
    assert((strings.find("abc","d") or -1) == -1)
    assert(strings.replace("aaaaa", "aa", "X") == "XXa")
    assert(strings.replace("x\0y\0", "\0", "") == "xy")
    assert(strings.replace("file", "", "!!") == "file")
    assert(join(strings.words("  a\tb\r\nc\x0bd\x0ce   "), "|") == "a|b|c|d|e")
    assert(len(strings.words(" \n\t")) == 0 && len(strings.lines("")) == 0)
    assert(join(strings.lines("a\r\nb\rc\n\n"), "|") == "a|b|c|")
    assert(len(strings.lines("\r\n")) == 1)
    assert(path.name("a/b//") == "b" && path.name("/") == "/")
    assert(path.parent("file") == "." && path.parent("/file") == "/")
    assert(path.extension(".profile") == "" && path.extension("a/.a.b") == "b")
    assert(path.extension("a.b/c") == "" && path.extension("song.") == "")
    assert(path.join("a/", "b") == "a/b" && path.join("a/b", "/c") == "/c")
    assert(("ab" |> strings.upper() |> strings.replace("A", "C")) == "CB")
    assert(([1, 2, 6] |> stats.mean() or -1.0) == 3.0)
}
'''


def unicode_checks():
    # Python's strict decoder is an independent oracle. Probe all lead bytes
    # plus overlong encodings, surrogates, truncations and valid boundaries.
    cases = [b"", "e\u0301 🐓\0".encode(), b"\xc0\x80", b"\xe0\x80\x80", b"\xed\xa0\x80",
             b"\xf0\x80\x80\x80", b"\xf4\x90\x80\x80", b"x\xe2\x82", b"\xf0\x9f\x90"]
    cases.extend(bytes([byte]) for byte in range(256))
    cases.extend(chr(n).encode() for n in (128, 2047, 2048, 0xd7ff, 0xe000, 0xffff, 65536, 0x10ffff))
    code = ['fn main() {', '    for s in [' + ','.join(map(literal, cases)) + '] {',
            '        let chars = utf8.chars(s) or ["bad"]',
            '        println(utf8.valid(s), " ", utf8.len(s) or -1, " ", len(chars), " ", join(chars, "") == s)',
            '    }', '}']
    lines = []
    for data in cases:
        try:
            n = len(data.decode("utf-8"))
        except UnicodeDecodeError:
            lines.append("false -1 1 false\n")
        else:
            lines.append(f"true {n} {n} true\n")
    return "\n".join(code), "".join(lines).encode()


def sort_checks():
    rng = random.Random(0xC05)
    xs = [rng.randrange(-99, 100) for _ in range(1025)] + [-2**63, 2**63-1]
    source = f'''fn main() {{
    let xs = {xs}
    let sorted = lists.sorted(xs)
    for n in sorted {{ println(n) }}
    assert(xs[0] == {xs[0]})
}}'''
    return source, "".join(f"{x}\n" for x in sorted(xs)).encode()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--vm-only", action="store_true")
    mode.add_argument("--arm64", action="store_true")
    parser.add_argument("--qemu")
    args = parser.parse_args()
    if args.qemu and not args.arm64:
        parser.error("--qemu requires --arm64")
    cox = args.compiler.resolve()
    registry = declarations()
    check_help(cox, registry)
    invalid = {name + "()": name + " expects " for name in registry}
    invalid.update({
        "math.max(1, 1.0)": "expected int",
        "math.ceil(0)": "expected float",
        "math.pow(2.0, 0.5)": "expected int",
        "stats.sum([true])": "expected [int] or [float]",
        'stats.median(["abc"])': "expected [int] or [float]",
        "lists.sorted([[2]])": "sorted expects",
        "lists.first(2)": "expected a list",
        "lists.slice([1], 0, 1.0)": "expected int",
        "lists.concat([1], [true])": "expected [int]",
        'strings.words(["a"])': "expected str",
        'strings.find("abc", 2)': "expected str",
        "utf8.chars(15)": "expected str",
        'path.join(true, "a")': "expected str",
        "math.missing(1)": "unknown function",
        "lists.first([1], [2])": "lists.first expects",
        "lists.frist([2])": "Did you mean 'lists.first'?",
        "sums.mean([1])": "unknown library",
    })
    for expression, reason in invalid.items():
        result = subprocess.run([cox, "check", "-"], input=f"fn main() {{ {expression} }}".encode(),
                                capture_output=True, timeout=10)
        if result.returncode != 1 or result.stdout or reason.encode() not in result.stderr:
            raise AssertionError((expression, result))

    traps = {
        "math.sqrt(-1.0)": "argument outside function domain",
        "math.clamp(0, 3, 2)": "argument outside function domain",
        "math.clamp(0.0, 3.0, 2.0)": "argument outside function domain",
        "math.abs(-9223372036854775808)": "integer overflow",
        "math.pow(0.0, -1)": "division by zero",
        "math.pow(2.0, 1024)": "float overflow",
        "stats.sum([9223372036854775807,1])": "integer overflow",
        "stats.sum([1e308, 1e308])": "float overflow",
        "lists.slice([1], -1, 1)": "index out of bounds",
        "lists.slice([1], 1, 0)": "index out of bounds",
        "lists.slice([1], 0, 2)": "index out of bounds",
    }
    with TemporaryDirectory() as tmp:
        path = Path(tmp) / "library.cox"
        binary = Path(tmp) / "library"
        target = ["--target", "arm64"] if args.arm64 else []
        runner = [args.qemu] if args.qemu else []

        def check(code, expected=b"", trap=None):
            path.write_text(code, encoding="utf-8")
            result = ((1, b"", f"cox: runtime error at line 2: {trap}\n".encode())
                      if trap else (0, expected, b""))
            run([cox, "run", path], result)
            if not args.vm_only:
                run([cox, "build", *target, path, "-o", binary], (0, b"", b""))
                run([*runner, binary], result)
                binary.unlink()

        examples = "\n".join(f"    println({expr})" for _, expr in registry.values())
        check("fn main() {\n" + examples + "\n}", "".join(f"{ANSWERS[k]}\n" for k in registry).encode())
        check(CONTRACTS)
        check(*unicode_checks())
        check(*sort_checks())
        for expr, message in traps.items():
            check("fn main() {\n    " + expr + "\n}", trap=message)
    print(f"{len(registry)} standard functions, {len(invalid)} malformed calls, {len(traps)} traps, "
          "snapshots, UTF-8 and sort differential checks passed")


if __name__ == "__main__":
    main()
