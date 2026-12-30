"""Synthetic report schema checks. No phone timings are used or generated."""
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import runpy
import unittest

api = runpy.run_path(str(Path(__file__).resolve().parents[1] / "tools/report.py"))
checked, describe = api["checked"], api["describe"]


def fixture(n=3, native=True, rust=True, rss=True):
    ids = ["edit", "check", "plan", "loop", "array", "shift"]
    if rust:
        ids += ["rustLoop", "rustArray"]
    result = dict(suite="CB1-N" if native else "CB1", passed=True, rounds=n, rust=rust,
                  device={"abi":"arm64-v8a", "model":"Example", "webView":"123"},
                  mode={3:"Quick", 7:"Standard", 15:"Extended"}[n], finished="test",
                  tests=[], order=[ids] * (n + 1), hostPssMaxKiB=9000,
                  conditions=[dict(round=i, hostPssKiB=9000) for i in range(-1, n+1)])
    for i, name in enumerate(ids):
        samples = [dict(batch=1, ms=j) for j in range(1, n+1)]
        stats = dict(minMs=1, maxMs=n, medianMs=n//2+1)
        warmup = dict(ms=55, batch=1)
        if native:
            stats["maxRssKiB"] = 0
            if rss:
                warmup["rssKiB"] = 99999
                samples[-1]["rssKiB"] = stats["maxRssKiB"] = 1000+i
        result["tests"].append(dict(id=name, name=name, samples=samples, stats=stats, warmup=warmup))
    if native:
        result.update(coxRssMaxKiB=1005 if rss else 0, rustRssMaxKiB=1007 if rss else 0)
    else:
        result.update(coxLinearMaxBytes=2097152)
    return result


def fixture2(n=7, rss=True):
    """Independent inner/outer timing patterns, including a slow warm-up."""
    result = fixture(n)
    result.update(suite="CB2-N", version="2.0", runtime="Cox 0.3.0",
                  rustVersion="rustc 1.101.0", tests=[], order=[],
                  coxRssMaxKiB=1008 if rss else 0,
                  rustRssMaxKiB=1004 if rss else 0,
                  vmRssMaxKiB=1005 if rss else 0)
    ids = ["aotLoop", "rustLoop", "vmLoop", "aotArray", "rustArray",
           "vmArray", "edit", "plan", "shift", "check"]
    engines = ["Cox AOT", "Rust AOT", "Cox VM"]*2 + ["Cox AOT"]*3 + ["Compiler"]
    for r in range(n+1):
        result["order"].append([ids[(r+i*(-1)**r) % len(ids)] for i in range(len(ids))])
    for i, (name, engine) in enumerate(zip(ids, engines)):
        items = [dict(batch=1, ms=j+2, ns=(n+1-j)*1000*(i+1)) for j in range(1, n+1)]
        warmup = dict(batch=1, ms=51, ns=50000000)
        stats = dict(minMs=3, maxMs=n+2, medianMs=n//2+3, maxRssKiB=0,
                     minInnerMs=0.001*(i+1), maxInnerMs=n*0.001*(i+1),
                     medianInnerMs=(n//2+1)*0.001*(i+1))
        if rss:
            warmup["rssKiB"] = 50000
            items[0]["rssKiB"] = stats["maxRssKiB"] = 1000+i
        result["tests"].append(dict(id=name, engine=engine, name=name, samples=items,
                                    stats=stats, warmup=warmup))
    return result


class Reports(unittest.TestCase):
    def summary(self, data):
        text = StringIO()
        with redirect_stdout(text):
            describe(checked(data))
        return text.getvalue()

    def test_webview(self):
        for rust in [False, True]:
            output = self.summary(fixture(native=False, rust=rust))
            self.assertIn("WebView 123", output)
            self.assertIn("Max Cox linear memory capacity 2.00 MiB", output)
            self.assertNotIn("Peak RSS", output)

    def test_native(self):
        for n in [3, 7, 15]:
            output = self.summary(fixture(n))
            self.assertIn("Peak RSS", output)
            self.assertIn("ABI arm64-v8a", output)
            self.assertNotIn("linear memory", output)
        self.assertIn("unavailable", self.summary(fixture(rss=False)))

    def test_v2(self):
        for n in [3, 7, 15]:
            out = self.summary(fixture2(n))
            self.assertIn("CB2-N", out)
            self.assertIn("Loop in-process time ratios   Cox AOT / Rust 0.500×", out)
            self.assertIn("Array in-process time ratios   Cox AOT / Rust 0.800×", out)
            self.assertIn("Max Cox AOT RSS", out)
            self.assertNotIn("WebView", out)
        self.assertIn("unavailable", self.summary(fixture2(rss=False)))

    def test_v2_malformed(self):
        for mutate in [
            lambda r: r.update(runtime="Cox 0.2.0"),
            lambda r: r.update(rust=False),
            lambda r: r.update(vmRssMaxKiB=0),
            lambda r: r["tests"][2].update(engine="Rust AOT"),
            lambda r: r["tests"][0]["samples"][0].update(ns=-1),
            lambda r: r["tests"][0]["samples"][0].update(ns=10**9),
            lambda r: r["tests"][0]["samples"][0].update(ns=1.2),
            lambda r: r["tests"][0]["warmup"].update(ns=0),
            lambda r: r["tests"][5]["stats"].update(minInnerMs=1),
            lambda r: r["tests"][3]["stats"].update(medianInnerMs=1),
            lambda r: r["tests"][2]["stats"].update(maxInnerMs=1),
            lambda r: r["tests"][6]["stats"].update(maxMs=float("inf")),
            lambda r: r["conditions"][2].update(thermal=3),
            lambda r: r["order"][1].reverse(),
        ]:
            report = fixture2()
            mutate(report)
            with self.assertRaises(ValueError):
                checked(report)

    def test_incomplete(self):
        for mutate in [
            lambda r: r.update(passed=False),
            lambda r: r.update(rust=False),
            lambda r: r["conditions"][2].update(round=7),
            lambda r: r["tests"][0]["stats"].update(medianMs=0),
            lambda r: r["tests"][1]["stats"].update(maxRssKiB=99999),
            lambda r: r["tests"][2]["samples"][0].update(rssKiB=-2),
            lambda r: r["tests"][3]["warmup"].update(ms=float("nan")),
            lambda r: r["tests"][4]["samples"][0].update(batch=2),
            lambda r: r.update(coxRssMaxKiB=99999),
            lambda r: r.update(rustRssMaxKiB=99999),
            lambda r: r.update(hostPssMaxKiB=99999),
        ]:
            report = fixture()
            mutate(report)
            with self.assertRaises(ValueError):
                checked(report)


if __name__ == "__main__":
    unittest.main()
