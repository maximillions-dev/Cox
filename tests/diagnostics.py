#!/usr/bin/env python3
"""Check the location and usefulness of standard-library name suggestions."""
import argparse
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler")
    parser.add_argument("--vm-only", action="store_true", help="accepted for the shared test runner")
    compiler = parser.parse_args().compiler

    def check(source):
        return subprocess.run([compiler, "check", "-"], input=source, text=True,
                              capture_output=True, timeout=10)

    # Expression, offending token, whole name to replace, suggested spelling.
    cases = [
        ('lines("a")', "lines", "lines", "strings.lines"),
        ("[1,2] |> mean()", "mean", "mean", "stats.mean"),
        ("stats.max(1,2)", "stats", "stats.max", "math.max"),
        ("stat.mean([1])", "stat", "stat.mean", "stats.mean"),
        ("lists.frist([2])", "frist", "lists.frist", "lists.first"),
        ("pritnln(42)", "pritnln", "pritnln", "println"),
        # Ambiguous between math.min and math.max, or between len and utf8.len.
        ("math.man(1,2)", "man", None, None),
        ('unknown.len("a")', "unknown", None, None),
        ("whatever.unknown()", "whatever", None, None),
    ]
    for expr, token, old, new in cases:
        line = "    " + expr
        source = "fn main() {\n" + line + "\n}\n"
        result = check(source)
        column = line.index(token) + 1
        underline = " " * (column + 1) + "^" + "~" * (len(token) - 1)
        if (result.returncode != 1 or result.stdout
                or not result.stderr.startswith(f"<stdin>:2:{column}: error: unknown ")
                or result.stderr.splitlines()[1:] != ["  " + line, underline]):
            raise AssertionError((expr, result))
        if new:
            fixed = check(source.replace(old, new, 1))
            if f"Did you mean '{new}'?" not in result.stderr or fixed.returncode:
                raise AssertionError((expr, result, fixed))
        elif "Did you mean" in result.stderr:
            raise AssertionError((expr, result))

    # Unqualified calls to user-defined functions still take precedence.
    result = check("fn lines(n: int) -> int { return n }\nfn main() { println(lines(3)) }")
    if result.returncode or result.stderr:
        raise AssertionError(result)
    print(f"{len(cases)} diagnostic locations, suggested fixes and user-defined call resolution passed")


if __name__ == "__main__":
    main()
