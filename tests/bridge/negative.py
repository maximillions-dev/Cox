#!/usr/bin/env python3
"""Check the public export ABI, object targets and rejected inputs without a JDK."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

parser = argparse.ArgumentParser()
parser.add_argument("compiler", type=Path)
parser.add_argument("--vm-only", action="store_true")
options = parser.parse_args()
cox = options.compiler.resolve()
fixture = Path(__file__).resolve().with_name("math.cox")
generator = fixture.parents[2] / "bridge/kotlin.py"
checks = 0


def run(*command, source="", error=""):
    global checks
    proc = subprocess.run(command, cwd=temp, capture_output=True, input=source,
                          text=True, timeout=15)
    if (proc.returncode != int(bool(error)) or error not in proc.stderr
            or (error and proc.stdout) or (not error and proc.stderr)):
        raise AssertionError((command, source, error, proc.returncode, proc.stdout, proc.stderr))
    checks += 1
    return proc.stdout


def check_abi():
    run(cox, "test", fixture)
    data = json.loads(run(cox, "exports", fixture))
    functions = data["functions"]
    if data["abi"] != 1 or [f["name"] for f in functions] != [
        "add", "okay", "greet", "describe", "now", "divide", "readByte", "echo", "forbidden",
        "scaleBy", "sampleAt"
    ]:
        raise AssertionError(data)
    if functions[3] != {
        "name": "describe", "result": "Label",
        "args": [{"name": "name", "type": "str"}, {"name": "n", "type": "int"},
                 {"name": "valid", "type": "bool"}],
        "fields": [{"name": "title", "type": "str"}, {"name": "amount", "type": "int"},
                   {"name": "active", "type": "bool"}],
    }:
        raise AssertionError(functions[3])

    if functions[-2]["result"] != "float" or functions[-1] != {
        "name": "sampleAt", "result": "Sample",
        "args": [{"name": "title", "type": "str"}, {"name": "value", "type": "float"}],
        "fields": [{"name": "title", "type": "str"}, {"name": "value", "type": "float"},
                   {"name": "positive", "type": "bool"}],
    }:
        raise AssertionError(functions[-2:])

    bad_arg = "export arguments must be int, float, bool or str"
    bad_result = "export must return int, float, bool, str or a nonempty flat struct"
    bad_field = "exported struct fields must be int, float, bool or str"
    many = ", ".join(f"a{i}: int" for i in range(101))
    for source, reason in [
        ("export struct A { n: int }", "expected fn after export"),
        ("export fn main() -> int { return 0 }", "main cannot be exported"),
        ("export fn f() -> int { return true }", "expected int, found bool"),
        (f"export fn f({many}) -> int {{ return a0 }}", "at most 100 arguments"),
        ("struct A { n: int } export fn f(a: A) -> int { return a.n }", bad_arg),
        ("enum E { One, Two } export fn f(e: E) -> int { return 1 }", bad_arg),
        ("export fn f(x: [int]) -> int { return x[0] }", bad_arg),
        ("export fn f(x: map[float]) -> int { return len(x) }", bad_arg),
        ("export fn f(x: int?) -> int { return 1 }", bad_arg),
        ("export fn f() {}", bad_result),
        ("export fn f() -> [int] { return [1] }", bad_result),
        ("export fn f() -> map[float] { return {} }", bad_result),
        ("export fn f() -> int? { return 1 }", bad_result),
        ("struct A {} export fn f() -> A { return A() }", bad_result),
        ("struct A { n: int } struct B { a: A } export fn f() -> B { return B(A(1)) }", bad_field),
        ("struct A { x: [int] } export fn f() -> A { return A([1]) }", bad_field),
    ]:
        for mode in ("check", "exports"):
            run(cox, mode, "-", source=source, error=reason)


def check_objects():
    obj = temp / "function.o"
    for target, machine in [("arm64", 183), ("x86_64", 62)]:
        run(cox, "build", fixture, "--target", target, "--export", "echo", "-o", obj)
        data = obj.read_bytes()
        if (data[:6] != b"\x7fELF\x02\x01" or data[16:20] != bytes([1, 0, machine, 0])
                or b"cox_export_echo\0" not in data):
            raise AssertionError(f"Expected a relocatable {target} ELF with the exported symbol")
        for name in ("sum", "missing"):
            run(cox, "build", fixture, "--export", name, "-o", obj,
                error=f"no exported function named '{name}'")
            if obj.read_bytes() != data:
                raise AssertionError("Failed export damaged the previous object")


def check_generator():
    run(sys.executable, generator, fixture, "--compiler", cox, "--out", temp / "floats",
        "--target", "sources", "--package", "dev.cox.test", "--module", "MathCases", "--compose")
    kt = (temp / "floats/kotlin/MathCases.kt").read_text()
    for declaration in ("fun rememberMathCasesScaleBy(value: Double, factor: Double): Double",
                        "fun rememberMathCasesSampleAt(title: String, value: Double): MathCases.Sample"):
        if declaration not in kt:
            raise AssertionError(declaration)

    src = temp / "shadow.cox"
    src.write_text("export fn bump(dev: int) -> int { return dev + 1 }", encoding="utf-8")
    run(sys.executable, generator, src, "--compiler", cox, "--out", temp / "shadow",
        "--target", "sources", "--package", "dev.cox.test", "--module", "Engine", "--compose")
    kt = (temp / "shadow/kotlin/Engine.kt").read_text()
    if "remember(dev) { Engine.bump(dev) }" not in kt:
        raise AssertionError("Kotlin parameter shadowed a generated package reference")

    src = temp / "bad.cox"
    good = "export fn f() -> int { return 1 }"
    for source, options, reason in [
        ("fn f() -> int { return 1 }", [], "Expected at least one export"),
        (good, ["--module", "System"], "Reserved class name"),
        (good, ["--module", "Double"], "Reserved class name"),
        (good, ["--library", "../outside"], "Invalid library name"),
        ("export fn native0() -> int { return 0 }", [], "JVM method name conflict"),
        ("export fn toString() -> str { return \"\" }", [], "JVM method name conflict"),
        ("struct Long { v: int } export fn f() -> Long { return Long(1) }", [],
         "Kotlin type name conflict"),
        ("struct Double { v: float } export fn f() -> Double { return Double(1.0) }", [],
         "Kotlin type name conflict"),
        (good + " export fn F() -> int { return 2 }", ["--compose"],
         "Remember function name conflict"),
    ]:
        src.write_text(source, encoding="utf-8")
        run(sys.executable, generator, src, "--compiler", cox, "--out", temp / "out",
            "--target", "sources", "--package", "dev.cox.test", *options, error=reason)


with TemporaryDirectory() as directory:
    temp = Path(directory)
    check_abi()
    if not options.vm_only:
        check_objects()
    check_generator()

print(f"{checks} Cox export and bridge checks passed")
