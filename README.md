# <img src="web/mark.svg" width="42" alt=""> cox

Cox is a small statically typed language for command-line tools and native libraries. Write a program, run it in the VM, then compile the same file to a standalone Linux executable for x86-64 or ARM64. The compiler includes both instruction encoders and both Linux runtimes.

**0.6.0-dev · experimental**  [Language](docs/language.md) · [Standard library](docs/standard.md) · [Offline playground](playground.html) · [Kotlin and Compose](docs/kotlin.md) · [Measurements](docs/footprint.md)

## First run

On Linux x86-64 or ARM64, install GNU Make and a C11 compiler with the system ELF headers. Run from the project root.

```sh
make
./cox new first.cox
./cox run first.cox Ada
./cox test first.cox
```

You should see `Hello, Ada!` and one passing test. Open `first.cox` and change the greeting. The test will show you whether the new text matches the expectation.

On other POSIX systems, try `make NATIVE=0 CC=clang` for the VM. On a phone, download [playground.html](playground.html) and open it locally. The [browser version](web/README.md) includes the compiler, example programs and tests. It works offline.

## Count words in a stream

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

This is [count.cox](examples/count.cox). Run it in the VM and as a standalone executable.

```sh
printf 'Blue green BLUE\n' | ./cox run examples/count.cox
./cox build examples/count.cox -o count
printf 'Blue green BLUE\n' | ./count
```

Both print `blue` with a count of 2, then `green` with a count of 1. A map keeps first-insertion order. `get` returns an optional value, and `or 0` supplies the starting count. The program holds one line and the distinct words, so the amount of memory depends on the vocabulary.

## Process a listening history

[plays.cox](examples/plays.cox) totals fractional playback times by artist. It keeps the input string in memory, parses one CSV record at a time and sorts the report. The [CSV parser](std/csv.cox) is written in Cox.

```sh
./cox run examples/plays.cox
./cox test examples/plays.cox
./cox std csv
```

Run the first command with a CSV path to use your own file. The first line must be `artist,seconds`. Quoted commas and multiline names work. An invalid record stops the program before it prints a partial report.

## Build for either CPU

Once built, the CLI needs no external assembler, linker, package manager or network to produce a standalone executable.

```sh
./cox build --target arm64 examples/hello.cox -o hello-arm
./cox build --target x86_64 examples/hello.cox -o hello-x86
./cox build examples/hello.cox -o hello
./hello Motion
```

The last command prints `Hello, Motion!`. The default target matches the compiler host. Use `cox run` for immediate execution in the VM. Use `cox build --object` to generate an ELF object for a platform linker. For Android, the [Kotlin bridge](docs/kotlin.md) links native objects with the NDK.

## Call Cox from Jetpack Compose

[<img src="compose/tempo.png" alt="Cox Tempo tap pad and note durations on Android" align="right" width="178">](compose/README.md)

Declare a function in a Cox module. The compiler checks what crosses the language boundary.

```cox
export fn quarter(bpm: int) -> int {
    assert(bpm > 0)
    return 60000 / bpm
}
```

In a Kotlin project with the bridge configured as `Tempo`, call `Tempo.quarter(120L)` to get `500L`. In a composable, `rememberTempoQuarter(bpm)` recalculates when the input changes. The compiler emits native objects. Gradle builds the Kotlin API, JNI glue and Android shared libraries.

The [Cox Tempo app](compose/README.md) uses this pattern for tap measurements and note lengths. Try it in Android Studio or open `tempo.cox` in the [offline playground](playground.html). See the [Kotlin guide](docs/kotlin.md) for Gradle, supported types and limitations.

<br clear="right">

## Scope and measurements

The compiler is written in C. Values use reference counting and collections copy on write. Maps have string keys. Floats are finite binary64 values. There is no package registry, task scheduler or general foreign import mechanism. Run trusted code only. The CLI can read local files.

The Linux x86-64 CLI built with GCC 14.2 measured 166,856 bytes. The [measurement notes](docs/footprint.md) include file sizes, sample inputs and peak memory estimates. The [Android benchmark](android/README.md) uses Cox 0.3.0. Its results describe that older compiler.

## Where to go next

- [Learn the language](docs/language.md) or [browse examples](examples/README.md). Run `./cox std` for the offline function index.
- [Inspect generated code](docs/native.md) and [run on ARM64](docs/arm.md).
- [Set up an editor](editors/README.md) or [install the CLI](docs/cli.md).
- [Run the tests and contribute](CONTRIBUTING.md). [Release notes](CHANGELOG.md) · [MIT license](LICENSE)
