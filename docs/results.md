# Cox 0.2.0 benchmarks

On this host Cox 0.2.0 built all four programs faster than rustc and used
less resident memory. Its greeting and integer loop also ran faster. Rust
finished the array and timestamp workloads sooner. The largest improvement
over Cox 0.1.0 was the timestamp shift, down from 60.87 ms to 15.03 ms.
These are small Linux command-line programs. The results tell us little
about larger applications or incremental builds.

Cox 0.2.0 and the earlier Cox 0.1.0 compiler measured **76,648** and **64,328 bytes**
respectively. Both embed the runtime and emit static Linux executables. The
file column below measures the executable produced from each sample program.
It excludes shared system libraries.

## Results

Each row shows medians from **7 fresh builds**, **15 launches** of the compiled
program and **3 separate runtime memory profiles**. Build RAM is the maximum
resident set reported by Linux for a single process. Run RAM is the largest
resident set observed by sampling each program. Both use KiB (1,024 bytes).

| Program | Tool | Build ms | Build KiB | File bytes | Run ms | Run KiB |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| hello | Cox | 2.571 | 768 | 5,972 | 0.271 | 40 |
| hello | Earlier Cox | 1.400 | 768 | 5,440 | 0.271 | 48 |
| hello | Rust | 118.671 | 83,124 | 336,312 | 1.255 | 1,068 |
| hello | rust-script | 177.778 | 82,800 | 336,312 | 1.292 | 1,068 |
| hello | Crisp | 207.739 | 107,080 | 336,504 | 1.390 | 1,064 |
| hello | Blood | 1,920.582 | 207,120 | 178,504 | 0.963 | 740 |
| loop | Cox | 1.610 | 768 | 6,036 | 50.405 | 36 |
| loop | Earlier Cox | 1.501 | 768 | 5,568 | 87.150 | 32 |
| loop | Rust | 114.586 | 91,564 | 336,848 | 60.367 | 1,064 |
| loop | rust-script | 193.093 | 91,688 | 336,848 | 61.119 | 1,068 |
| loop | Crisp | 220.030 | 103,384 | 336,848 | 60.841 | 1,064 |
| loop | Blood | 2,358.159 | 212,772 | 207,176 | 62.490 | 772 |
| array | Cox | 2.560 | 768 | 6,420 | 13.462 | 7,852 |
| array | Earlier Cox | 2.593 | 768 | 6,016 | 46.792 | 7,848 |
| array | Rust | 148.520 | 99,560 | 337,312 | 10.006 | 8,880 |
| array | rust-script | 234.586 | 99,944 | 337,312 | 8.928 | 8,880 |
| array | Crisp | 304.579 | 111,748 | 337,872 | 10.212 | 9,012 |
| array | Blood | 2,083.136 | 213,032 | 215,368 | 9.101 | 8,716 |
| shift | Cox | 2.009 | 896 | 11,412 | 15.031 | 60 |
| shift | Earlier Cox | 1.690 | 896 | 12,288 | 60.874 | 84 |
| shift | Rust | 474.201 | 118,444 | 354,376 | 4.460 | 1,100 |
| shift | rust-script | 552.944 | 118,600 | 354,376 | 4.343 | 1,100 |

[Raw trials](../bench/raw.csv) · [Medians and timing ranges](../bench/medians.csv) ·
[Source programs](../bench/cases) · [Earlier release report](results-0.1.md)

## What ran

- **hello** prints one fixed greeting. Launch overhead dominates this case.
- **loop** applies a dependent 64-bit integer recurrence 10 million times.
- **array** fills one million 64-bit integers and sums them in a permuted order.
  The payload alone occupies 8,000,000 bytes. Crisp appends zeros to initialize
  its array. Blood uses unsigned indexes.
- **shift** moves timestamps in 10,000 generated UTF-8 lyrics lines by −250 ms.
  Inputs include metadata, repeated timestamps and accents. Buffering and
  string allocation affect this whole-program result. Only Cox and the Rust
  variants have ports of this workload here.

The shared Debian 13 x86-64 host reported an Intel Xeon Platinum 8573C.
Cox used GCC 14.2 and GNU binutils for the compiler's own release build.
For each sample, Cox wrote an ELF file directly.

- **Rust** with rustc 1.101.0, LLVM 23.1.8 and the standard library. The flags
  were `--edition=2021 -C opt-level=3 -C panic=abort -C overflow-checks=yes -C strip=symbols`.
  The explicit overflow checks match Cox's checked arithmetic.
- **rust-script 0.36.0** with Cargo 1.101.0, the same Rust source and a fresh
  release cache per build. Panic, overflow and stripping settings matched
  the Rust baseline. `--wrapper /bin/echo` returned the built executable's path.
  Run time measures launching that executable directly, excluding the script runner.
- **Crisp 1.16.0**, a Rust transpiler. The driver times `crisp emit` and the same
  rustc command in sequence, sums their times and reports the larger memory value.
- **Anomaly Blood 0.0.25**, store vintage `e480e909`, with Clang 19.1.7.
  This is a separate compiler. The driver invokes `blood build --release`.

## Reading the numbers

After a warmup, the driver shuffled tool and workload order each round with
seed 8843. Builds had nine logical CPUs available and fresh output directories.
Native runs used a single logical CPU after another warmup. A small C launcher
measured elapsed time from fork through exit. Each executable's stdout was
checked byte for byte, including the memory profiles. Input generation and
copying binaries were outside the timer. Filesystem caches stayed warm.
All trials are included. Scheduling noise on this shared host can outweigh
small differences.

Linux `wait4` reports a high-water RSS for the largest individual process
in a build, so the build column can understate the combined cost of parallel
tools. Accounting is coarse for tiny programs. The supplemental `profile`
phase sampled proportional memory for the compiler process group three times
per case. `group_pss_kib` can miss short spikes and workers outside that group.

Tiny executables sometimes report zero RAM via `wait4`. The `snapshot` phase
instead polls `/proc/PID/smaps_rollup` and holds the first stdout write with a
full pipe before draining it. RSS includes shared pages in full. The CSV also
includes proportional and private memory at the largest observed RSS. Sampling
can miss brief peaks. For example, Cox 0.2.0 released its array before flushing
stdout. The first write showed only 36 KiB, while the live program reached
7,852 KiB. The table uses the latter.

## Reproduce

Use x86-64 Linux, a readable `/proc` including the child process's `syscall`
and `smaps_rollup` files, Python 3.10+, a C compiler, GNU Make, GNU binutils
and an installed Rust toolchain. Run from the repository root.

```sh
make release
python3 bench/run.py
python3 bench/table.py build/bench/medians.csv
```

The default command compares this checkout with rustc and writes fresh CSV files to
`build/bench/`. To repeat all rows, install the optional tools above on
`PATH` and point `--previous` at a Cox 0.1.0 release binary.

```sh
python3 bench/run.py --previous /path/to/cox-0.1.0/cox --rust-script --crisp --blood
```

The driver uses local tools and offline Cargo. It accepts `--dest`, `--builds`,
`--runs`, and `--profiles` for other output directories or sample counts.
`make bench` runs a separate Cox-only smoke benchmark.
