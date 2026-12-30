# Cox on Linux x86-64

## Reading one record at a time

The [listening report](../examples/plays.cox) reads 50,000 CSV records for 500 artists and prints their sorted totals. In 0.5.0 it parsed every record before doing any arithmetic. The development version calls `csv_next` and releases each parsed record after updating the artist's total. It still holds the entire input string. Memory also grows with the number of distinct artists and the largest record.

| Version | VM sampled peak RSS | Native sampled peak RSS | Native executable |
| --- | ---: | ---: | ---: |
| 0.5.0 | 9,480 KiB | 10,400 KiB | 24,272 bytes |
| 0.6.0-dev | 2,080 KiB | 944 KiB | 24,528 bytes |

Both runs used GCC 14.2 on the same shared Linux host reporting an Intel Xeon Platinum 8573C. Each value is the median of five sampled maxima. The driver checked every byte of output. These samples can miss short peaks. Host load varied, so this comparison makes no claim about speed.

Use the [commands below](#reproduce) in each checkout. In a Git clone, `git worktree add --detach ../cox-baseline v0.5.0` creates a separate directory for the original release.

## 0.5.0 release measurements

These measurements describe one build on a shared Linux host reporting an AMD EPYC 9V74. They include subprocess startup and I/O. They do not predict speed on a phone or establish a ranking against other languages.

### Files on disk

| File | 0.4.0 | 0.5.0 |
| --- | ---: | ---: |
| x86-64 CLI, GCC 14.2 `-Os` | 101,224 B | 166,856 B |
| Static ARM64 CLI, Zig 0.15.2 `-Oz` | 127,200 B | 189,168 B |
| x86-64 hello program | 6,356 B | 6,356 B |
| ARM64 hello program | 11,232 B | 11,232 B |

The x86-64 CLI grew by 65,632 bytes. It carries the VM, the front end, both CPU encoders, the CSV module, offline help and two runtime images per architecture. Reachability analysis selects the smaller image for programs using only the original primitives. A program using maps, float operations or a dotted library call includes the larger runtime. It currently includes those features together. See [the native compiler](native.md).

### Measured examples

The table reports median elapsed milliseconds over 15 runs after three warmups per command. Each row uses the release compiler. **VM** includes compilation. **Native** runs an already-built executable. **Build** includes writing a fresh executable or replacing the prior output. Every run checks output. In five separate runs a Linux sampler reads `/proc/PID/smaps_rollup` and keeps the maximum RSS observed in each run. The table reports the median of those five maxima in KiB.

| Program | ELF bytes | Build ms | VM ms | Native ms | VM RSS KiB | Native RSS KiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [Hello](../examples/hello.cox) | 6,356 | 0.821 | 0.843 | 0.321 | 956 | 40 |
| [Word count](../examples/count.cox) | 15,440 | 0.813 | 23.872 | 14.280 | 956 | 56 |
| [Listening report](../examples/plays.cox) | 24,272 | 1.350 | 86.073 | 27.623 | 9,480 | 10,392 |

- Word count reads 25,000 lines containing 100,000 words. Only three distinct keys survive. More distinct words will use more memory.
- The report parses 50,000 CSV rows, groups 500 artists and sorts the output. It retains the whole input and parsed rows. The native version used more resident memory than the VM in this run. The two paths use different allocators.
- Sampled RSS includes resident program pages and private data. It excludes untouched virtual allocations and may miss brief peaks. The sampler blocks the first output write during memory checks so that very short processes can be observed. Timed runs have no such intervention. Timings below one millisecond are particularly sensitive to process launch and scheduling.

## Reproduce

Run on Linux x86-64 with a C compiler, Python 3.10+ and readable per-process memory statistics.

```sh
make release
python3 bench/footprint.py build/release/cox --sample
```

The [driver](../bench/footprint.py) generates both inputs in a temporary directory. Without `--sample` it reports the kernel's `wait4` high-water figure. The kernel can report zero for short runs. This is a missing measurement. The script reuses [clock.c](../bench/clock.c) and [memory.py](../bench/memory.py) so the timing and sampling procedures can be inspected separately.

ARM64 executables were tested with QEMU for correctness. All timings here come from native x86-64 processes.
