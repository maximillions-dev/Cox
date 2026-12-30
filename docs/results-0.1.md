# Measurements and verification

## Local results

The release compiler measured **64,328 bytes** on Debian 13 x86-64, built with GCC 14.2 and GNU binutils. The runtime is embedded in that file. The compiler links to glibc. The generated executables are static.

The following table records one run of `make bench` on a shared Linux host reporting an Intel Xeon Platinum 8573C. Times are in milliseconds. Each column is an independent median of 31 fresh processes after three warmups, including process startup, source and file I/O where applicable. The driver checks the output of every sample.

| Program | Native file, bytes | Check | Build | Compile and run in VM | Run native file |
| --- | ---: | ---: | ---: | ---: | ---: |
| Greeting with one name | 5,888 | 2.083 | 1.696 | 1.978 | 0.345 |
| Sum two valid arguments and skip one | 6,400 | 1.505 | 1.562 | 1.587 | 0.520 |
| Shift 1,000 LRC lines by −250 ms | 12,288 | 2.173 | 2.764 | 10.080 | 5.755 |

For small inputs process launch and scheduling noise can dominate. A build sample can therefore finish faster than a separate check sample. The LRC driver sends and receives data through pipes. Warm filesystem caches and local hardware affect these numbers. No Rust or Blood compiler was benchmarked.

## Reproduce

```sh
make clean
make bench
python3 tools/bench.py build/release/cox --rounds 101
```

## Correctness checks

Run from the repository root. The release and development compilers share the same tests.

```sh
make test
make release
python3 tests/run.py build/release/cox
python3 tests/generative.py build/release/cox --seed 192 --rounds 250
make NATIVE=0 test
```

- The integration suite performs 172 process checks with the native backend and 94 in a VM-only build. It covers successful programs, diagnostics, runtime faults, safe output replacement, repeatable builds, ELF headers, examples and embedded tests.
- The longer differential command checks 250 seeded programs and 10 boundary cases. Python computes the expected results independently, including signed division, checked overflow, byte strings and shared lists. Both backends must match the expected output bytes, diagnostics and status.
- During development, the host compiler and VM also passed the integration suite and 110 differential cases under AddressSanitizer and UndefinedBehaviorSanitizer. The native output contains the regular freestanding runtime. LeakSanitizer was unavailable under process tracing. Separate runtime allocation checks reached zero live object bytes after the stress cases.
- An additional development run compiled 3,000 deterministic mutations of sample programs in check mode without a crash. These one-off stress checks supplement the two included Python suites.

The tests exercise the implementation on this host. They do not prove correctness for every program, platform or compiler build.
