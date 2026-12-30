#!/usr/bin/env python3
"""Check and summarize Cox Bench JSON files (CB2-N and older CB1/CB1-N)."""
import argparse
import json
import math
from pathlib import Path
import statistics

CB2 = {
    "aotLoop": "Cox AOT", "rustLoop": "Rust AOT", "vmLoop": "Cox VM",
    "aotArray": "Cox AOT", "rustArray": "Rust AOT", "vmArray": "Cox VM",
    "edit": "Cox AOT", "plan": "Cox AOT", "shift": "Cox AOT",
    "check": "Compiler"
}
MODES = {3: "Quick", 7: "Standard", 15: "Extended"}


def memory_kib(item, key):
    """NativeRun omits unavailable readings and emits 0 for an unknown peak."""
    value = item.get(key, 0)
    if type(value) is not int or value < 0:
        raise ValueError(f"Invalid {key} value")
    return value


def timing(value):
    if type(value) not in (float, int) or not math.isfinite(value) or value < 0:
        raise ValueError("Missing or invalid timing")
    return value


def check_stats(test, values, suffix):
    expected = {"median": statistics.median(values), "min": min(values), "max": max(values)}
    for key, value in expected.items():
        if not math.isclose(timing(test["stats"][key+suffix]), value):
            raise ValueError(f"{test['name']} {key+suffix} disagrees with raw samples")


def check_native(report):
    """Recompute peak values on the same sample boundaries as NativeRun.java."""
    current = report["suite"] == "CB2-N"
    n = report["rounds"]
    if report["mode"] != MODES[n] or report["rust"] is not True:
        raise ValueError("Invalid native mode or missing Rust reference")
    if [c["round"] for c in report["conditions"]] != list(range(-1, n + 1)):
        raise ValueError("Missing native condition snapshot")
    if any(c.get("thermal", 0) >= 3 for c in report["conditions"]):
        raise ValueError("Severe thermal status should have cancelled this run")
    host = max(memory_kib(c, "hostPssKiB") for c in report["conditions"])
    if "hostPssMaxKiB" not in report or memory_kib(report, "hostPssMaxKiB") != host:
        raise ValueError("Host PSS disagrees with condition snapshots")
    engines = {"Cox AOT": "coxRssMaxKiB", "Rust AOT": "rustRssMaxKiB"}
    if current:
        engines["Cox VM"] = "vmRssMaxKiB"
    peaks = {field: 0 for field in engines.values()}
    for test in report["tests"]:
        engine = "Rust AOT" if test["id"].startswith("rust") else "Cox AOT"
        if current:
            engine = CB2[test["id"]]
            if test["engine"] != engine:
                raise ValueError(f"{test['id']} has the wrong execution engine")
        for sample in [test["warmup"], *test["samples"]]:
            total = timing(sample["ms"])
            if sample["batch"] != 1:
                raise ValueError("Invalid native sample batch")
            memory_kib(sample, "rssKiB")
            if current:
                ns = sample["ns"]
                if type(ns) is not int or ns <= 0 or ns/1e6 > total:
                    raise ValueError("Invalid in-process time")
        if current:
            check_stats(test, [s["ns"]/1e6 for s in test["samples"]], "InnerMs")
        # Warm-up RSS, like warm-up time, is excluded from the summary.
        peak = max(memory_kib(s, "rssKiB") for s in test["samples"])
        if "maxRssKiB" not in test["stats"] or memory_kib(test["stats"], "maxRssKiB") != peak:
            raise ValueError(f"{test['name']} RSS disagrees with samples")
        if engine in engines:
            key = engines[engine]
            peaks[key] = max(peaks[key], peak)
    for key, expected in peaks.items():
        if key not in report or memory_kib(report, key) != expected:
            raise ValueError(f"{key} disagrees with measured peaks")


def checked(report):
    suite = report["suite"]
    if suite not in ("CB1", "CB1-N", "CB2-N") or report["passed"] is not True:
        raise ValueError("Use a completed Cox Bench run")
    n = report["rounds"]
    if type(n) is not int or n not in MODES or len(report["conditions"]) != n+2:
        raise ValueError("Unexpected sample count")
    ids = ["edit", "check", "plan", "loop", "array", "shift"]
    if report["rust"]:
        ids.extend(["rustLoop", "rustArray"])
    if suite == "CB2-N":
        ids = list(CB2)
        if report["version"] != "2.0" or report["runtime"] != "Cox 0.3.0" or report["rustVersion"] != "rustc 1.101.0":
            raise ValueError("Unexpected CB2-N runtime")
    if [t["id"] for t in report["tests"]] != ids:
        raise ValueError("Workload set changed")
    if len(report["order"]) != n+1 or any(sorted(row) != sorted(ids) for row in report["order"]):
        raise ValueError("Incomplete round")
    if suite == "CB2-N":
        for r, order in enumerate(report["order"]):
            step = -1 if r % 2 else 1
            if order != [ids[(r + step*i) % len(ids)] for i in range(len(ids))]:
                raise ValueError("Job order differs from CB2-N")
    for test in report["tests"]:
        values = [timing(s["ms"]) for s in test["samples"]]
        if len(values) != n:
            raise ValueError("Incomplete workload")
        check_stats(test, values, "Ms")
    if suite != "CB1":
        check_native(report)
    return report


def mib(kib):
    return f"{kib/1024:.2f} MiB" if kib else "unavailable"


def describe(report):
    d = report["device"]
    native = report["suite"] != "CB1"
    current = report["suite"] == "CB2-N"
    platform = ("ABI "+str(d.get("abi", "unknown")) if native
                else "WebView "+str(d.get("webView", "unknown")))
    print(" / ".join(str(item) for item in [report["suite"], report["mode"], report["finished"],
          d.get("model", "Unknown device"), platform]))
    if current:
        print("In-process medians and ranges in ms. Total includes process launch and exit.")
        print(f"{'Workload':<28} {'In process':>11} {'Min':>10} {'Max':>10} {'Total':>10} {'Peak RSS':>14}")
        for test in report["tests"]:
            s = test["stats"]
            print(f"{test['name']:<28} {s['medianInnerMs']:11.4f} {s['minInnerMs']:10.4f} "
                  f"{s['maxInnerMs']:10.4f} {s['medianMs']:10.4f} {mib(s['maxRssKiB']):>14}")
        stats = {t["id"]: t["stats"] for t in report["tests"]}
        for task in ("Loop", "Array"):
            native_ms = stats["aot"+task]["medianInnerMs"]
            rust_ms = stats["rust"+task]["medianInnerMs"]
            vm_ms = stats["vm"+task]["medianInnerMs"]
            print(f"{task} in-process time ratios   Cox AOT / Rust {native_ms/rust_ms:.3f}×   "
                  f"Cox VM / Cox AOT {vm_ms/native_ms:.3f}×")
        print("The VM path includes compilation. AOT programs were compiled before packaging.")
    else:
        if native:
            print("Fresh process per sample, including startup. Peak child RSS excludes warm-up.")
        columns = f"{'Workload':<22} {'Median ms':>11} {'Min':>10} {'Max':>10} {'Warm-up':>10}"
        print(columns + (f" {'Peak RSS':>14}" if native else ""))
        for test in report["tests"]:
            s = test["stats"]
            row = (f"{test['name']:<22} {s['medianMs']:11.3f} {s['minMs']:10.3f} "
                   f"{s['maxMs']:10.3f} {test['warmup']['ms']:10.3f}")
            print(row + (f" {mib(s['maxRssKiB']):>14}" if native else ""))
    if report["hostPssMaxKiB"]:
        print("Max sampled host PSS", mib(report["hostPssMaxKiB"]))
    if current:
        print("Max Cox AOT RSS", mib(report["coxRssMaxKiB"]))
        print("Max Rust AOT RSS", mib(report["rustRssMaxKiB"]))
        print("Max Cox VM RSS", mib(report["vmRssMaxKiB"]))
    elif native:
        print("Peak child RSS across six Cox workloads", mib(report["coxRssMaxKiB"]))
        print("Peak child RSS across two Rust workloads", mib(report["rustRssMaxKiB"]))
    else:
        print(f"Max Cox linear memory capacity {report['coxLinearMaxBytes']/1048576:.2f} MiB")
    values = report["conditions"]
    if any(x.get("powerSave") for x in values):
        print("Battery saver was active.")
    thermal = max(x.get("thermal", -1) for x in values)
    if thermal >= 0:
        print("Max Android thermal status", thermal)
    print()


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("runs", nargs="+", type=Path)
    args = p.parse_args()
    for path in args.runs:
        try:
            describe(checked(json.loads(path.read_text(encoding="utf-8"))))
        except (ValueError, TypeError, KeyError, OSError, OverflowError, AttributeError) as e:
            p.error(f"{path} could not be read as a complete Cox Bench report ({e})")
