![Cox — small language, native code](docs/banner.svg)

Cox is a small, statically typed programming language for command-line tools and native libraries. Its compiler is written in C, with a bytecode VM and direct x86-64 and ARM64 machine-code generation. It does not use Rust, LLVM or an external assembler to compile standalone programs.

[Language guide](docs/language.md) · [Standard library](docs/standard.md) · [Offline playground](playground.html) · [Kotlin and Compose](docs/kotlin.md) · [Benchmarks](docs/footprint.md)

**0.6.0-dev** · Experimental · [MIT license](LICENSE)

## Hello, Cox

```cox
fn main() {
    let name = get(args(), 0) or "world"
    println("Hello, ", name, "!")
}
```

Save as `hello.cox`. On Linux x86-64 or ARM64, with GNU Make, a C11 compiler and system ELF headers installed, run these commands from the Cox checkout.

```sh
make
./cox run hello.cox Motion
./cox build hello.cox -o hello
./hello Motion
```

Both executions print `Hello, Motion!`. The VM compiles and runs immediately, while `build` writes a standalone ELF executable.

On other POSIX systems (including macOS), try `make NATIVE=0 CC=clang` for the VM. For a no-install option, download [playground.html](playground.html) from GitHub using **Download raw file**, then open it in a modern browser. The compiler and examples are embedded in the page and work offline.

## Small tools, real programs

Count words from standard input with a map, optional values and a loop.

```cox
fn main() {
    var counts: map[int] = {}
    while true {
        let row = line() or break
        for word in strings.words(strings.lower(row)) {
            counts[word] = (get(counts, word) or 0) + 1
        }
    }
    for word, count in counts {
        println(word, "\t", count)
    }
}
```

```sh
printf 'Blue green BLUE\n' | ./cox run examples/count.cox
```

```text
blue    2
green   1
```

Maps preserve insertion order, optional values can use `or` for defaults or early exits, and the program stores a line at a time plus the distinct words.

- [Listening report](examples/plays.cox) — parse CSV, aggregate fractional playback times and sort results.
- [Timestamp shift](examples/shift.cox) — adjust LRC lyric timestamps from a pipe.
- [Integer sum](examples/sum.cox) — filter and add command-line arguments.

Use `./cox new first.cox` to scaffold a program with a test, `./cox test first.cox` to run its tests, and `./cox std` to explore the built-in functions offline. See [more examples](examples/README.md).

## Targets and interoperability

```sh
./cox build --target x86_64 examples/hello.cox -o hello-x86
./cox build --target arm64 examples/hello.cox -o hello-arm
```

The default target is the compiler host. Both Linux code generators and runtimes are included in a native-enabled compiler. No external assembler, linker, package manager or network is required for standalone ELF output. Use `--object` to generate an ELF object for a platform linker.

| Target | Support |
| --- | --- |
| Linux x86-64 / ARM64 | VM, native executables and ELF objects |
| macOS / other POSIX | Portable VM build; no native Mach-O output |
| Android ARM64 / x86-64 | Kotlin JNI bridge using the NDK |
| Browser | Offline WebAssembly compiler and VM |

The [native compiler guide](docs/native.md) explains runtime selection and code generation, and the [ARM64 guide](docs/arm.md) covers cross-compiling and testing.

### Kotlin and Jetpack Compose

[<img src="compose/tempo.png" alt="Cox Tempo app on Android" align="right" width="170">](compose/README.md)

Define a native calculation in Cox:

```cox
export fn quarter(bpm: int) -> int {
    assert(bpm > 0)
    return 60000 / bpm
}
```

With the [Kotlin bridge](docs/kotlin.md) configured as `Tempo`, call `Tempo.quarter(120L)` for the result `500L`, or use the generated `rememberTempoQuarter(bpm)` in a composable.

The bridge generates a typed Kotlin API, JNI glue and native objects. Gradle links and packages the native libraries. Keep UI, state and Android services in Kotlin. Cox cannot import arbitrary Kotlin libraries or declare Compose UI directly.

<br clear="right">

## Footprint

Recorded Linux x86-64 measurements from the **0.5.0 release**, including startup and I/O.

| Program | Native ELF | VM (median) | Native (median) | VM sampled RSS | Native sampled RSS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Hello | 6,356 B | 0.843 ms | 0.321 ms | 956 KiB | 40 KiB |
| Word count (100k words) | 15,440 B | 23.872 ms | 14.280 ms | 956 KiB | 56 KiB |

The complete x86-64 CLI was 166,856 bytes, including both CPU backends. RSS is a sampled peak and can miss brief allocations. These results describe one release build on a shared Linux host, not expected timings on every device or a comparison against Rust.

[Full measurements, current CSV memory improvements and reproducible methodology](docs/footprint.md) · [Older Android benchmark (0.3.0)](android/README.md)

## Project status

Cox has built-in integers, finite binary64 floats, strings, lists, maps with string keys, records, enums, optional values and a standard library. Memory management uses reference counting and copy-on-write collections.

This is an experimental language. There is no package registry, task scheduler or general foreign import mechanism. The VM CLI can read local files; run trusted code only.

To develop Cox, install Python 3 and Node.js alongside the C toolchain.

```sh
make verify
```

See [CONTRIBUTING.md](CONTRIBUTING.md) for testing and cross-target checks, [editor setup](editors/README.md) for syntax support, [CLI reference](docs/cli.md) for installation and commands, and [CHANGELOG.md](CHANGELOG.md) for release history.
