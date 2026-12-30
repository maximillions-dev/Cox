# Rebuilding the Linux ARM64 runtime

The Cox compiler carries an extended Linux runtime in [arm64_rt.h](../src/arm64_rt.h) and a compact one in [arm64_core_rt.h](../src/arm64_core_rt.h).
The ARM64 backend writes instructions for the user program and appends this
runtime. An ordinary Cox build uses the checked-in header. LLVM is needed only
to regenerate it.

## Reproduce the header

From the repository root, point `LLVM_BIN` at the directory containing
`clang`, `ld.lld`, `llvm-nm` and `llvm-objcopy`. The version used for the
release is Clang 19.0.1 from Android NDK r28c for Linux x86-64. The tools
target freestanding AArch64 Linux. The embedded image uses no Android or
glibc headers, objects or libraries.

```sh
export LLVM_BIN="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin"
sh tools/arm64-runtime.sh --check
```

The check rebuilds the image in a temporary directory and compares every
byte with the committed header. Other LLVM versions can produce different
machine instructions. When updating the runtime or intentionally changing
toolchains, regenerate and test the result.

```sh
sh tools/arm64-runtime.sh
sh tools/arm64-runtime.sh --check
make
```

Keep the header in sync with [runtime.c](../src/runtime.c),
[runtime.h](../src/runtime.h), [arm64_linux.c](../src/arm64_linux.c) and
[arm64_linux.ld](../src/arm64_linux.ld). Changes to the common runtime may
also require rebuilding the x86-64 image.

## Image layout

- The runtime contains the same Cox primitives as the VM, a small allocator
  and Linux system calls for allocation, I/O and process exit.
- The runtime text and constant data are linked together at virtual offset
  zero. Calls use offsets extracted from the linked symbol table.
- The generated file places runtime text on a 4096-byte boundary. This
  preserves the 4 KiB page offsets used by ARM64 `ADRP` instructions.
- The linker leaves an extra 64 KiB before zero-initialized data. The
  writable mapping can start at the preceding 64 KiB boundary without
  making any code writable. This virtual gap costs no file bytes.
- The linker rejects initialized writable data and dynamic relocations.
  The target kernel supplies zero-filled storage for the writable segment.
