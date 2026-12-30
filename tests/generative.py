#!/usr/bin/env python3
"""Differential tests. Python computes expected bytes, never a Cox backend.

Run from the repository root:
    python3 tests/generative.py ./cox
    python3 tests/generative.py ./cox --seed 0x1234 --rounds 100 --vm-only
"""
import argparse
import random
import subprocess
import sys
import tempfile
from pathlib import Path


def trunc_div(a, b):
    # Use exact integers even past the range where floats can represent them.
    return (abs(a) // abs(b)) * (-1 if (a < 0) != (b < 0) else 1)


def expression(rng, depth):
    if not depth or rng.randrange(5) == 0:
        x = rng.randint(-500, 500)
        return f"identity({x})", x
    lhs, a = expression(rng, depth - 1)
    rhs, b = expression(rng, depth - 1)
    op = rng.choice(["+", "-", "*", "/", "%", "pick"])
    if op == "pick":
        return f"pick({lhs}, {rhs})", a if a < b and a != 0 else b
    if op in ("/", "%") and (b == 0 or (a == -(2**63) and b == -1)):
        op = "+"
    if op == "+":
        result = a + b
    elif op == "-":
        result = a - b
    elif op == "*":
        result = a * b
    elif op == "/":
        result = trunc_div(a, b)
    else:
        result = a - trunc_div(a, b) * b
    if not -(2**63) <= result < 2**63:
        return lhs, a
    return f"({lhs} {op} {rhs})", result


def literal(data):
    return '"' + "".join(f"\\x{c:02x}" for c in data) + '"'


def map_snapshot(rng, src, expected):
    # Exact eighths keep the oracle independent of decimal rounding. Overwrite
    # a future row on the first iteration, then remove each visited key.
    original = {}
    src.append("    var rows: map[[float?]] = {}")
    for i in range(rng.randint(3, 8)):
        row = [None] + [rng.randint(-128, 128) / 8 for _ in range(rng.randint(1, 4))]
        rng.shuffle(row)
        original[str(i)] = row
        items = ", ".join("none" if x is None else f"some({x})" for x in row)
        src.append(f'    rows["{i}"] = [{items}]')
    target = str(rng.randrange(1, len(original)))
    delta = rng.randint(1, 16) / 8
    src.append(f"""    let snapshot = rows
    for key, samples in rows {{
        var row = samples
        row[0] = some((row[0] or 0.0) + {delta})
        rows = remove(rows, key)
        rows["{target}"] = row
        rows[key + "!"] = row
    }}
    for table in [snapshot, rows] {{
        for key, samples in table {{
            for sample in samples {{ println(key, ":", sample or -999.0) }}
        }}
    }}""")
    changed = original.copy()
    for key, samples in original.items():
        row = samples.copy()
        row[0] = (0.0 if row[0] is None else row[0]) + delta
        del changed[key]
        changed[target] = row
        changed[key + "!"] = row
    for table in (original, changed):
        for key, samples in table.items():
            for x in samples:
                expected.extend(f"{key}:{x if x is not None else -999.0}\n".encode())


def program(seed):
    rng = random.Random(seed)
    src = ["""fn identity(n: int) -> int { return n }
fn pick(a: int, b: int) -> int {
    if a < b && a != 0 { return a }
    return b
}
fn main() {"""]
    expected = bytearray()

    def show(code, value):
        src.append(f"    println({code})")
        expected.extend(value + b"\n")

    for _ in range(30):
        code, result = expression(rng, rng.randrange(2, 6))
        show(code, str(result).encode())

    def sample():
        return bytes(rng.choice(b"abc|,\x00\xff\n\t") for _ in range(rng.randrange(10)))

    def vector(name, values):
        src.append(f"    var {name} = [{', '.join(map(literal, values))}]")

    # Two mutable aliases and one snapshot. Mutating an alias must not change
    # the other two, including when the value being pushed is from itself.
    original = [sample() for _ in range(rng.randint(2, 12))]
    vector("left", original)
    src.extend(["    var right = left", "    let saved = left"])
    lists = {"left": original[:], "right": original[:], "saved": original}
    for _ in range(30):
        name = rng.choice(["left", "right"])
        values = lists[name]
        other = rng.choice(list(lists))
        j = rng.randrange(len(lists[other]))
        code, value = f"{other}[{j}]", lists[other][j]
        if rng.randrange(2):
            value = sample()
            code = literal(value)
        if rng.randrange(2):
            src.append(f"    {name} = push({name}, {code})")
            values.append(value)
        else:
            i = rng.randrange(len(values))
            src.append(f"    {name}[{i}] = {code}")
            values[i] = value
        sep = sample()
        show(f"join({name}, {literal(sep)})", sep.join(values))
    for name, values in lists.items():
        show(f'join({name}, "|")', b"|".join(values))
        i = rng.randrange(-3, len(values) + 4)
        show(f'get({name}, {i}) or "fallback"', values[i] if 0 <= i < len(values) else b"fallback")

    for _ in range(16):
        data, sep = sample() * 3, sample()
        if rng.randrange(2):
            start = rng.randrange(len(data) + 1)
            sep = data[start:start + rng.randrange(10)]
        parts = data.split(sep) if sep else [bytes([byte]) for byte in data]
        show(f'join(split({literal(data)}, {literal(sep)}), ":")', b":".join(parts))
        show(f'contains({literal(data)}, {literal(sep)})', b"true" if sep in data else b"false")
        start, end = sorted(rng.choices(range(len(data) + 1), k=2))
        show(f'slice({literal(data)}, {start}, {end}) |> trim()', data[start:end].strip())
    map_snapshot(rng, src, expected)
    src.append("}")
    return "\n".join(src) + "\n", bytes(expected)


def cases(seed, rounds):
    for i in range(rounds):
        source, out = program(seed + i)
        yield f"seed {seed + i}", source, (0, out, b"")
    # Cross the signed limits in both directions, exercising the backend's
    # overflow exits rather than constant or literal checking.
    for code, error in [
        ("identity(9223372036854775807) + 1", "integer overflow"),
        ("identity(-9223372036854775808) - 1", "integer overflow"),
        ("identity(-9223372036854775808) / -1", "integer overflow"),
        ("identity(-9223372036854775808) % -1", "integer overflow"),
        ("-identity(-9223372036854775808)", "integer overflow"),
        ("identity(3037000500) * 3037000500", "integer overflow"),
        ("1 / identity(0)", "division by zero"),
        ("1 % identity(0)", "division by zero"),
        ('"abc"[identity(-1)]', "index out of bounds"),
        ("[1, 2, 3][identity(3)]", "index out of bounds"),
    ]:
        source = "fn identity(n: int) -> int { return n }\nfn main() {\n    println(" + code + ")\n}\n"
        message = f"cox: runtime error at line 3: {error}\n".encode()
        yield code, source, (1, b"", message)


def run(command, expected):
    result = subprocess.run(command, capture_output=True, timeout=10, stdin=subprocess.DEVNULL)
    if expected is None and result.returncode == 0:
        return
    if (result.returncode, result.stdout, result.stderr) == expected:
        return
    raise SystemExit(f"{command!r}\nexpected {expected!r}\n"
                     f"received {(result.returncode, result.stdout, result.stderr)!r}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("compiler")
    parser.add_argument("--seed", type=lambda s: int(s, 0), default=0xC0)
    parser.add_argument("--rounds", type=int, default=20)
    parser.add_argument("--vm-only", action="store_true")
    opt = parser.parse_args()
    if opt.rounds < 1:
        parser.error("--rounds must be positive")
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "generated.cox"
        binary = Path(directory) / "generated"
        count = 0
        for label, source, expected in cases(opt.seed, opt.rounds):
            path.write_text(source, encoding="ascii")
            try:
                run([opt.compiler, "run", str(path)], expected)
                if not opt.vm_only:
                    run([opt.compiler, "build", str(path), "-o", str(binary)], None)
                    run([str(binary)], expected)
                    binary.unlink()
            except (SystemExit, subprocess.TimeoutExpired, OSError):
                print(f"Failed case {label}\n{source}", file=sys.stderr)
                raise
            count += 1
    engines = "VM" if opt.vm_only else "VM and native"
    print(f"{count} programs passed against Python on {engines} (seed {opt.seed})")


if __name__ == "__main__":
    main()
