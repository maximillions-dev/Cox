# <img src="web/mark.svg" width="42" alt=""> cox

Cox is a small statically typed language for command-line tools and native libraries. Write a program, run it in the VM, then compile the same file to a standalone Linux executable for x86-64 or ARM64. The compiler includes both instruction encoders and both Linux runtimes.

**0.5.0 · experimental**  [Language](docs/language.md) · [Standard library](docs/standard.md) · [Offline playground](playground.html) · [Kotlin and Compose](docs/kotlin.md) · [Measurements](docs/footprint.md)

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

From a source checkout, run `make` on Linux. The binary archives include a ready-to-run `./cox`.

```sh
printf 'Blue green BLUE\n' | ./cox run examples/count.cox
./cox build examples/count.cox -o count
printf 'Blue green BLUE\n' | ./count
```

Both print `blue` with a count of 2, then `green` with a count of 1. A map keeps first-insertion order. `get` returns an optional value, and `or 0` supplies the starting count. The program holds one line and the distinct words, so the amount of memory depends on the vocabulary.

## Work with real data

[plays.cox](examples/plays.cox) turns a listening history CSV into a sorted report. It handles quoted commas, fractional seconds, repeated artists and malformed rows. The parser is [written in Cox](std/csv.cox) and bundled with the compiler.

```sh
./cox run examples/plays.cox
./cox test examples/plays.cox
./cox std stats
./cox eval 'stats.mean([120.5, 180.0]) or 0.0'
```

The last command prints `150.25`. Type `./cox std` for the full index. To try this without a local toolchain, open [playground.html](playground.html) in a browser and choose `plays.cox`.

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

## From pipe to program

Take a stream of integers, ignore broken rows, and double the rest.

```sh
printf '3\nskip\n21\n' | ./cox each '(parse_int(it) or continue) * 2'
```

That prints `6` and `42`. Now use the same expression to make a standalone tool.

```sh
./cox build --each '(parse_int(it) or continue) * 2' -o double
printf '3\nskip\n21\n' | ./double
```

This build of `double` measured 6,228 bytes. Copy it to another x86-64 Linux machine. It needs just the kernel. The original compiler, source file and C library can stay behind.

## Try it

**Browser** · Download [playground.html](playground.html) using GitHub's **Download raw file** button and open it locally. It includes the real compiler and VM, examples, tests, an export viewer and a view of the instructions. The page works offline. [Playground guide](web/README.md)

[![Cox playground running the playlist example with four tracks, editable input and a total duration](docs/playground.png)](playground.html)

**Linux x86-64** · The release binary uses glibc. Building the compiler from source needs GNU Make, a C11 compiler such as GCC or Clang and the system ELF headers. Both native runtimes are included.

**Linux ARM64** · The [static ARM64 CLI](docs/arm.md) includes both encoders. The project tests the ARM64 compiler and its generated code under QEMU.

**Other POSIX systems** · Try `make NATIVE=0 CC=clang` for the portable VM. Building this way skips the ELF backend and GNU binutils. There is no native Windows port.

From the extracted folder or a built checkout, try these commands.

```sh
./cox eval '6 * 7'
./cox run examples/queue.cox < examples/queue.txt
./cox run examples/shift.cox -250 < examples/sample.lrc
./cox test examples/shift.cox
./cox new first.cox
./cox run first.cox Motion
```

The first queue totals four tracks in `14m 1s`. The shift tool moves LRC timestamps 250 ms earlier, including multiple timestamps on one line. Redirect it to a separate output file when working with your own lyrics.

## A taste of the language

```cox
enum Event { Play(str), Seek(int), Pause }

fn describe(event: Event) -> str {
    return match event {
        Play(title) => "Playing " + title,
        Seek(ms) => "Jump to " + text(ms) + " ms",
        Pause => "Paused",
    }
}

fn main() {
    for event in [Event.Play("Farol"), Event.Seek(1500), Event.Pause] {
        event |> describe() |> println()
    }
}

test "pause has a label" {
    assert(describe(Event.Pause) == "Paused")
}
```

Add `Stop` to `Event`. The compiler points to the incomplete match and names the missing case. [Try the full decoder](examples/events.cox).

- **Handle missing data at the call site.** `T?` represents a possible value. Recover with `or`, skip a row with `or continue`, or propagate absence with `?`.
- **Keep a snapshot.** `let old = board` shares storage until an edit needs a copy. [Conway's Game of Life](examples/life.cox) updates a generation while reading its predecessor.
- **Get the same checks in native code.** Integer overflow, invalid indexes and division by zero report their source line. For an index that might miss, use `get(items, i)`.
- **Inspect the compiler.** `./cox ir examples/sum.cox` prints verified instructions. The [native backend](docs/native.md) translates them directly to machine code.

## How light is it?

On this release build, the stripped Linux x86-64 CLI is 166,856 bytes. The static ARM64 CLI is 189,168 bytes. Each includes the VM and both native code generators. A build of `examples/hello.cox` is 6,356 bytes for x86-64 and 11,232 bytes for ARM64. File sizes vary with the runtime bootstrap and toolchain.

The [size and memory notes](docs/footprint.md) include the cost of these additions and a reproducible benchmark. The [Android benchmark](android/README.md) contains 0.3.0 binaries. The [older Linux comparison](docs/results.md) covers 0.2.0 and other tools. Neither measures 0.5.0.

## Commands

| Invocation | Effect |
| --- | --- |
| `cox std [NAME]` | List functions or show examples for a namespace or function. |
| `cox new file.cox` | Create a starter file and its first test. Existing files are left intact. |
| `cox eval EXPR [ARGS...]` | Evaluate a single expression. |
| `cox each EXPR [ARGS...]` | Evaluate once per input line. `it` holds the text and `nr` counts from 1. |
| `cox run FILE [ARGS...]` | Compile to memory and run on the VM. |
| `cox check FILE` | Type-check the program, its imports and tests. Libraries need no `main`. |
| `cox test FILE` | Run embedded tests, stopping on the first failure. |
| `cox exports FILE` | Print JSON signatures and record layouts for a library. |
| `cox build --export NAME FILE -o FILE.o` | Emit one exported function for a native library. |
| `cox ir FILE` | Show the optimized instructions and stack heights. |
| `cox build FILE [-o BIN]` | Write a static Linux ELF for the host CPU. Existing unrelated files are protected. |
| `cox build --target arm64 FILE -o BIN` | Target ARM64 or select `x86_64` for x86-64. |
| `cox build --object FILE -o FILE.o` | Emit a linkable ELF object for the selected CPU. |
| `cox build --each EXPR -o BIN` | Build a line filter. Use `--eval` for a one-shot expression. |

Pass `-` as a source filename to read source from stdin. Use `make install PREFIX="$HOME/.local"` for a user-local install. [Editor setup](editors/README.md) covers VS Code, VSCodium, Vim and Neovim.

## Status

The compiler is written in C. It uses reference counting with copy-on-write collections. A program can read local files with your permissions, so run trusted code. The language has no user-defined generics, package registry, built-in task scheduler or general foreign imports. Maps accept string keys. Float operations use finite binary64. See [limits and failures](docs/language.md#limits-and-failures).

[Examples](examples/README.md) · [Release notes](CHANGELOG.md) · [Testing and contributions](CONTRIBUTING.md) · [MIT license](LICENSE)
