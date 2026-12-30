# Contributing to Cox

A small program that demonstrates one issue is a useful contribution. Include the output of `./cox --version`, your OS and architecture, the exact command and its input. Replace private data with a small synthetic example. Mention whether the problem occurs in the VM, the native executable or both.

## First build

Use GNU Make and a C11 compiler such as GCC or Clang. Native targets use the system ELF headers and checked-in runtime images. See [native bootstrapping](docs/native.md) for how to refresh them. Python 3.10 or newer runs the checks. The main build and tests work offline.

```sh
make
make test
make stress
./cox run examples/events.cox
./cox ir examples/events.cox
```

With Node.js 20 or newer, `make verify` runs both suites above and tests the checked-in WebAssembly playground. It needs no SDK or package downloads. For just the VM, use `make NATIVE=0 test stress`. Make rebuilds the CLI when you change `CC`, `CPPFLAGS`, `CFLAGS`, `LDFLAGS` or `NATIVE`. If you replace the compiler at the same path, use `make -B cox` to force a rebuild. `make clean` deletes the local `cox` executable and `build/`. Keep personal files outside those paths.

## Where to look

| Change | Entry points |
| --- | --- |
| Source files, imports, tokens and byte columns | [src/scan.c](src/scan.c) |
| Syntax, type checking, match lowering and CLI expressions | [src/compiler.c](src/compiler.c) |
| Instruction verification, peephole optimization and dumps | [src/ir.c](src/ir.c) |
| Interpreter | [src/vm.c](src/vm.c) |
| Value layout, ownership, byte strings and I/O | [src/runtime.c](src/runtime.c) |
| ARM64, linkable objects and Android | [src/arm64.c](src/arm64.c), [src/object.c](src/object.c), [Android tests](android/README.md) |
| x86-64 encoding and native runtime | [src/native.c](src/native.c), [src/linux.c](src/linux.c), [design notes](docs/native.md) |
| Kotlin and Jetpack Compose | [Bridge guide](docs/kotlin.md), [generation](bridge/kotlin.py), [Android sample](compose/README.md) |
| Browser runner and editor | [web/README.md](web/README.md) |
| Comparative measurements | [bench/run.py](bench/run.py), [methodology](docs/results.md) |

## Library and compiler changes

The [function index](src/standard.def) drives offline help and library identifiers. Keep the [type rules](src/library.inc), [runtime](src/standard.inc) and [contract tests](tests/library.py) in sync. After editing [the CSV module](std/csv.cox), run `python3 tools/pack-std.py`. An ordinary build uses the checked-in module header. For changes to the shared runtime regenerate the [two native targets](docs/native.md) and the [playground](web/README.md).

## Making a change

1. Start with a failing example. [tests/features.py](tests/features.py) has a `both` helper for checking output on the VM and x86-64. A diagnostic test should check the relevant part of the error.
2. Keep the change focused. For a language change, include an example, update [the reference](docs/language.md) and keep both editor definitions in sync. All complete `cox` code fences in the documentation are compiled by `make test`.
3. Run `make test stress`. Optimizations must preserve left-to-right evaluation, traps, source lines, aliasing and the behavior of `or` and `?`. When changing shared compiler or VM sources, refresh the [playground](web/README.md) and run `make test-web`.
4. In a pull request, describe the user-visible effect and the exact commands you ran. Include the random seed for a failing generated case. For performance changes, compare outputs and report the baseline, machine, settings and variation.

### More thorough checks

Every CI run tests fixed cases and a new group of generated programs. To replay a single failing seed, pass its printed number with `--rounds 1`. Use `make test-arm64` on Linux with QEMU user mode installed. Set `QEMU=/path/to/qemu-aarch64` if it is outside your PATH. To compare the offline page with a fresh build, set `WASI_SDK_PATH` to WASI SDK 35 and run `make check-playground`.

```sh
python3 tests/generative.py ./cox --seed 192 --rounds 250
make test-web
make bench
```

The generated tests compare against independent integer computations in Python.
`make test-web` needs Node 20 or newer. Browser UI tests are optional. On Linux, run `sh tests/bridge/run.sh` with a JDK and kotlinc to check the Kotlin boundary. Run `cd compose && ./gradlew :app:assembleRelease` to exercise the Android build and shrinking rules.
For compiler and VM instrumentation on Linux, run the following in your checkout.

```sh
CFLAGS='-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -no-pie' \
  UBSAN_OPTIONS=halt_on_error=1 make test stress
```

The freestanding runtime embedded into native programs has its own build flags.
These sanitizers cover the host compiler and VM. Native behavior is checked by executing the emitted programs.

## Good first projects

- Add one minimal malformed input and expected diagnostic to `tests/features.py`.
- Add a useful stdin filter to `examples/`, its expected output and a test.
- Add a generator for a new combination of language features to `tests/generative.py`. Compare it to a separate implementation in Python.

## Packaging

On Linux x86-64, `make dist` builds an archive from a clean Git checkout into `build/dist/`. It includes source, the native CLI, the offline playground and a checksum manifest. The binary archive includes the full source tree and MIT license.

Run `python3 tools/release.py --arm64 --bundle` to include the [Zig cross-build](docs/arm.md) and a Git bundle. The bundle option expects `main` and the version tag to point to the current commit. It includes their history and excludes other tags. Verify the version's manifest in that directory with `sha256sum -c cox-VERSION-SHA256SUMS.txt`, replacing `VERSION` with the value from `./cox --version`.

Contributions are distributed under the [MIT license](LICENSE).
