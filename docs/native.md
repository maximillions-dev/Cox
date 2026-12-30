# The native compiler

On ARM64 and x86-64 Linux, `cox build` writes a static, position-independent ELF executable. The output includes the program's machine code and a small runtime for collections, strings, I/O and diagnostics. A built program needs only the Linux kernel.

## Choosing a runtime

The emitter walks only functions reachable from the entry point. If they need a map, a floating-point operation or a dotted standard function, it appends the extended runtime. Otherwise it uses the compact runtime. Both variants come from the same [source](../src/runtime.c). The compact build defines `COX_CORE_ONLY`. Both checked-in headers per CPU are regenerated together.

A float occupies one unboxed 64-bit slot. Arithmetic and comparisons use SSE2 or AArch64 scalar floating-point instructions in native programs. The emitters check zero divisors and non-finite results. The VM uses the equivalent checked operations in the shared runtime. The scanner and formatter share [binary64 conversion](../src/decimal.h) with the statistics implementation. Scalar conversions and string-keyed maps preserve the ordinary value stack and reference-counting rules.

## Inspect a build

Run from the project root on either supported Linux CPU. The empty search path in the second command demonstrates that compiling a Cox program needs no external compiler, assembler or linker.

```sh
make
PATH=/nonexistent ./cox build examples/hello.cox -o build/hello
./build/hello Motion
wc -c build/hello
readelf -W -l build/hello
./cox ir examples/hello.cox
```

Expect `Hello, Motion!` and three program headers. The first load segment contains the ELF headers, literal pool, generated code and runtime text with read and execute permissions. The second reserves zero-filled writable memory for runtime globals. A GNU stack header requests a non-executable stack. There is no interpreter segment, dynamic dependency list or section table. The eight bytes `COX-ELF1` at file offset 232 identify prior outputs so the CLI can avoid replacing unrelated executables. This marker provides no authenticity guarantee.

## Direct ARM64 output

[arm64.c](../src/arm64.c) writes AArch64 instruction words into a buffer. Each function uses `x19` for the current frame, `x20` for the end of the value arena and `x21` for the depth budget. The first six locals occupy callee-saved registers. Every branch target has a known stack depth. Conditional branches that might exceed the short displacement use an inverted condition and a longer jump. Generated images are limited to 128 MiB.

The AArch64 emitter checks the high half of a signed product against the sign extension of its low half. It guards hardware division by zero and the minimum signed integer divided by −1. Constant division uses shifts and high-half multiplication. The [Linux runtime](arm64-runtime.md) starts on a 4 KiB boundary. Its writable segment is separate and aligned to 64 KiB.

## Link with the platform runtime

```sh
./cox build --object examples/hello.cox -o build/hello.o
cc -std=c11 -O2 src/entry.c src/runtime.c build/hello.o -o build/linked
./build/linked Motion
readelf -Wr build/hello.o
```

Use a linker matching the target. Both backends emit [ELF64 objects](../src/object.c) directly. Each has one global entry named `cox_entry`. Its argument points to a caller-owned arena of `CX_STACK_SLOTS` words. Only the jumps to `cx_fail` and `cx_op` need relocations. [entry.c](../src/entry.c) sets up process arguments, invokes the generated entry and flushes output. The C compiler handles this runtime support. All program instructions come from the Cox encoder.

The [Android build](../android/native/README.md) packages one independently linked program per workload and ABI. Run `./cox build --target arm64 --object examples/hello.cox -o build/mobile.o` to make the corresponding object for Android ARM64. Use an NDK linker for the Android host. A freestanding Linux executable is intended for Linux.

## Direct x86-64 output

**Runtime bootstrap.** Regular builds use [x86_rt.h](../src/x86_rt.h). To refresh it on x86-64 Linux after runtime changes, run `make regen-x86` and follow the [ARM64 instructions](arm64-runtime.md) for the other target. [native.mk](../native.mk) uses a C11 compiler and GNU binutils once. It compiles the shared [runtime](../src/runtime.c) and [Linux system calls](../src/linux.c) as freestanding position-independent code. The [linker script](../src/linux.ld) fixes relative offsets and rejects writable initialized data and dynamic relocations. [embed.sh](../tools/embed.sh) turns the resulting code and symbol offsets into a header embedded in the compiler.

**Building a program.** [native.c](../src/native.c) starts from the entry function and follows direct calls. It emits only reachable functions, instructions and referenced strings. Branches and calls use signed 32-bit relative offsets, which limit an image to just under 2 GiB. Forward references form lists in their own patch fields. The emitter resolves these lists as it encounters labels, then aligns and appends the runtime. The runtime's zero-filled segment consumes no file bytes.

**Running a function.** The [IR verifier](../src/ir.c) computes the stack height at each instruction. This gives the emitter fixed offsets for argument, local and expression slots. The result arrives in `rax`. A caller passes a frame pointer in `rdi` and the source line in `esi`. Register `r15` holds the current frame, `r13` bounds the value stack, and `r12d` counts available calls. The VM and native backend both enforce the limits in [runtime.h](../src/runtime.h).

## Inside a loop

The x86-64 emitter keeps up to three frequently accessed loop locals in `rbx`, `rbp` and `r14`. These registers survive calls. The top expression can stay in `rax`. A local or small literal can serve as an arithmetic operand, and a comparison can branch directly. Before combining instructions, the emitter checks whether another path can jump into the middle of the sequence.

For `total += xs[i]`, the emitter can read `total` after computing the right side. This saves a trip through an expression slot. It looks ahead at most 32 instructions, stopping at writes, calls, branches and merge points.

| Operation | Generated code | Safety check |
| --- | --- | --- |
| `len(xs)`, `xs[i]` or a string byte | A `peek` instruction in the IR lets the emitter read a local's length or scalar element directly. | An unsigned comparison rejects indexes below zero and at or above the length. Reads of reference-valued elements still retain the child through the runtime. |
| `xs[i] = x` | A unique scalar list can be updated with a single store after the checks. | The emitter checks the element mask, owner count and bounds. Shared lists and lists of references use the runtime for copying and reference counts. |
| `n / d` or `n % d` for positive constant `d` | Powers of two use shifts. Other divisors use the high half of a signed product with a precomputed reciprocal. | A sign adjustment preserves truncation toward zero. Other divisors use checked hardware division, including traps for zero and for the minimum integer divided by `-1`, even for remainder. |

The compiler calculates the reciprocal with 128-bit integer arithmetic. The emitted program needs only baseline x86-64 instructions. Addition, subtraction, multiplication and negation check the overflow flag and report the original source line on failure.

## Verification

```sh
python3 tests/generative.py ./cox --seed 192 --rounds 100
python3 tests/native_extra.py ./cox
./cox build examples/shift.cox -o build/shift
./cox run examples/shift.cox -250 < examples/sample.lrc > build/vm.lrc
./build/shift -250 < examples/sample.lrc > build/native.lrc
cmp build/vm.lrc build/native.lrc
```

The [generated programs](../tests/generative.py) compare each backend with independent Python results. The [arithmetic and indexing suite](../tests/native_extra.py) checks thousands of quotient and remainder pairs against exact Python integers. It also exercises calls inside loops, list snapshots, byte reads and bounds traps. Pass `--vm-only` to either Python script on a portable build.
