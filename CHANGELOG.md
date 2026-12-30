# Release notes

## Unreleased

- Read a CSV record with `csv_next(input, offset)`. The [listening report](examples/plays.cox) now drops each row after adding its duration to the running total. The [memory comparison](docs/footprint.md) uses the same 50,000 input rows on both versions.
- Suggest the qualified function name if a library call has a missing or incorrect namespace. For example, `lines(s)` now suggests `strings.lines(s)`.
- Exit with an error when redirected CLI output fails, including a failed final write of the JSON from `cox exports`.
- Add `make verify`, `make test-arm64` and `make check-playground`. Release packages now carry a versioned playground filename.

## 0.5.0

- Add finite binary64 `float` values, decimal exponents, explicit numeric conversions, checked arithmetic and Kotlin `Double` exports. Float arithmetic emits SSE2 and AArch64 instructions.
- Add `map[T]` with string keys, ordered iteration, optional lookup and copy-on-write snapshots. Later duplicate keys replace earlier values without moving them.
- Add [the standard library](docs/standard.md) and `cox std`. Ship [CSV support written in Cox](std/csv.cox) inside the CLI and offline playground.
- Add [word count](examples/count.cox) and [listening history](examples/plays.cox) examples, editor support, cross-target tests and [reproducible footprint measurements](docs/footprint.md).
- Keep the smaller Linux runtime for programs that use only the original primitives. The compiler now carries both variants.

**Source compatibility.** `float` and `map` are type names. Rename conflicting identifiers. New builtin functions include `keys`, `values`, `has`, `remove` and `parse_float`. Integer division and the meaning of string indexes are unchanged. The `std/` prefix is reserved for bundled modules without a file extension. Rebuild linked objects with the matching runtime.

## 0.4.0

- Mark library functions with `export fn`. Inspect their checked signatures with `cox exports`. Compile a selected entry point to a named ELF object with `cox build --export NAME`.
- Add an [embedding API](src/embed.h) with per-call storage, independent threads, recoverable errors and a checked 64 KiB value stack.
- Generate Kotlin, JNI, R8 rules and optional Compose helpers from the compiler's JSON interface. See the [integration guide](docs/kotlin.md).
- Build [Cox Tempo](compose/README.md) for ARM64 and x86-64 Android with Material 3. The separate Cox Bench 2.0 binaries remain the original 0.3.0 benchmark.
- Run the tempo engine and inspect exports in the offline playground. Add native, JVM and source diagnostic tests and editor highlighting for `export`.

## 0.3.0

- Build directly for ARM64 or x86-64 from either Linux host with `cox build --target arm64` or `--target x86_64`. The existing x86-64 backend now also emits relocatable objects.
- Add a direct AArch64 instruction encoder, checked signed arithmetic, register-backed locals, fast scalar indexing, constant division and a freestanding Linux runtime.
- Emit linkable objects with `--object -o FILE.o`. The [POSIX host](src/entry.c) links with the shared runtime on Linux and Android.
- Ship [Cox Bench 2.0](android/README.md) with matched native Cox, Rust and VM workloads. It records two clocks, memory readings and per-round condition snapshots.
- Extend cross-target tests with signed arithmetic, error diagnostics, deep recursion, large frames, long branches and distant literals.

## 0.2.0

The release adds single-expression programs, pattern matching and an offline playground. A Cox compiler built for x86-64 Linux can turn a command-line expression into a standalone ELF with `build --eval` or `build --each`.

### Language and CLI

- Declare enums with named variants and optional payloads. Match enums, optionals, booleans, integers and strings. Incomplete finite matches identify a missing case.
- Evaluate expressions with `cox eval`. Use `cox each` for line processing with `it` and `nr`. Use `-` as a source path for stdin.
- See a suggested spelling for unambiguous near misses on variables or functions.
- Run the compiler and VM in a browser using [one offline HTML file](playground.html), or on [Linux ARM64](docs/arm.md) using the static portable CLI.

### Performance

- The compiler verifies stack behavior before and after optimization. It folds safe integer constants and shortens the lifetime of temporary references.
- The x86-64 backend keeps common loop locals in registers, speeds up remainder by positive constants, and inlines checked access to eligible list entries and bytes.
- The runtime buffers redirected output and reuses storage for small values.
- In the [interleaved benchmark](docs/results.md), time for a million-element array fell from 46.79 to 13.46 ms and timestamp shifting fell from 60.87 to 15.03 ms. The x86-64 compiler grew from 64,328 to 76,648 bytes.

### Upgrading from 0.1.0

- Rename identifiers named `enum`, `match` and declarations that conflict with the new `flush` builtin. Existing literals, optional syntax, pipelines and test blocks continue to work.
- If a process on the other end of a pipe needs a response immediately, call `flush()`. Standard output going to a terminal still writes immediately. Existing executables contain their original runtime. Rebuild them to pick up the changes.
- Use the updated [editor definitions](editors/README.md) for the new keywords and snippets.

## 0.1.0

First implementation of the C11 frontend, verified instruction representation,
portable VM and direct Linux x86-64 ELF builder. Introduced checked integers,
byte strings, lists, structs, optionals, imports and embedded tests.
[Original measurements](docs/results-0.1.md).
