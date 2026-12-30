# Cox Bench 2.0 · CB2-N

An offline Android companion to Cox 0.3.0. The default screen measures the same integer loop and array operation three ways. The two native versions are compiled ahead of time (AOT). The third reads Cox source and runs it through the bytecode VM. The app includes five Cox AOT workloads in total, two Rust references, two VM workloads and a compiler check.

## Run on a phone

1. Install the APK on 64-bit ARM or x86 Android 8 or later. It updates the same-signed v1 app. If you want to keep a previous report handy, export it before updating. Version 2 uses separate history and retires the old WebView suite.
2. Let the phone cool. For a comparison with another phone or build, use the same charge state, battery saver setting, mode and foreground conditions. Keep the benchmark visible.
3. Tap **Extended**, then **Start benchmark**. The first pass warms the device and file caches. The next 15 rounds count. Quick and Standard collect 3 and 7 rounds.
4. On completion, compare the **In process**, **Total time** and **Peak RAM** tabs. A Cox/Rust time ratio below 1 means Cox took less time. Tap a test for its samples.
5. Use **Copy report** or **Share report** for the summary. **Save JSON** includes the raw times, order, RSS, warm-ups and condition snapshots. **Last run** opens the latest successful result. **Forget result** removes it.

The app requests no permissions. All input is synthetic or bundled. Nothing uploads automatically. Reports contain the device model, manufacturer, OS version, processor count, ABI, system memory, power and thermal readings and timestamps. There is no device ID. Failed or interrupted runs discard incomplete scores.

## What the clocks measure

| Metric | Boundary |
| --- | --- |
| In process | The same C wrapper reads CLOCK_MONOTONIC just before the program entry and after its stdout flush. This includes the program’s runtime setup, allocation, computation and I/O. VM rows also include reading and compiling source. |
| Total time | Android elapsed realtime from immediately before starting the child until it exits. Includes launch, dynamic loading, program work, memory probing and teardown. Fixture staging and answer validation happen outside the interval. |
| Peak RAM | Largest measured child VmHWM from /proc/self/status after execution. Includes shared resident pages. An unavailable reading is shown as n/a. |
| Host PSS | Highest proportional memory sample for the Android interface before and between rounds. Keep this separate from child RSS. |

Each sample uses a fresh process. The app rotates and reverses test order, checks every answer byte for byte and reports medians and ranges. It stops on a wrong answer, exit failure, malformed timing, backgrounding, timeout or severe thermal status at a sampling boundary. Battery temperature measures the battery. CPU conditions and scheduler decisions can still vary. Compare the two AOT rows **within a run**. Earlier CB1-N times measured launch to exit, with a different suite and timing wrapper.

| Input | Correctness check |
| --- | --- |
| 2,000,000 dependent multiply, add and remainder steps | 1,495,447,523 |
| Fill 200,000 signed 64-bit integers and sum in permuted order | 92,941,158,829 |
| Five-song setlist | Every row, 1,105 seconds total and 95 seconds remaining |
| 100-song setlist | Every generated start time, UTF-8 title, duration and total |
| Shift 1,000 generated LRC lines by −250 ms | All bytes including repeated tags, metadata and accents |
| Check the setlist source | Successful compilation and empty stdout |

Both numeric programs use checked signed arithmetic. Rust uses an optimized preallocated buffer for the array. Cox allocates it dynamically and checks shared ownership before writes. Both costs are visible in the report. The setlist and timestamp cases have no Rust counterparts.

## Inspect, rebuild and test

Run from this directory with Python 3.10 or later.

```sh
python3 tools/report.py /path/to/Cox-Bench-*.json
python3 tests/report.py
```

For the APK use Linux, Android SDK Platform 35 and Build Tools 35.0.0, JDK 17 or 21, Python 3.10+, zip and sha256sum. The packaged native binaries are included so this step needs no Gradle, Rust toolchain or network.

```sh
export ANDROID_HOME="$HOME/Android/Sdk"
sh build.sh
```

The output is `build/Cox-Bench.apk`. The first local build generates a signing key under `.signing/`. The distributed source excludes private keys. A differently signed APK cannot update the supplied demo. Export any existing report before changing your installation.

The [native build notes](native/README.md) explain how to regenerate every executable and run the workloads on Linux. [Source license](LICENSE) · [Native notices](native/NOTICE.txt)
