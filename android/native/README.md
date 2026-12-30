# Native builds for Cox Bench

Cox Bench targets Android API 26+ on arm64-v8a and x86_64. Each `lib*.so` file is an Android PIE executable. The filenames allow Android to extract the appropriate architecture into its app-owned library directory. All loadable segments are aligned to 16 KiB.

## Which code runs

| File | Origin |
| --- | --- |
| libloop.so, libarray.so, libsetlist.so, libshift.so | Cox 0.3.0 emits ELF objects from [Cox source](../programs). The NDK links these with the [POSIX entry point](../../src/entry.c), [Cox runtime](../../src/runtime.c) and timer. The four binaries contain no VM or Cox compiler. |
| libcox.so | Cox compiler and interpreter for VM and compiler-check rows |
| librust.so | Two [Rust kernels](../rust/kernels.rs), rustc 1.101.0, optimization level 3, checked overflow, fat LTO and a small C argument dispatcher |

Each object contains the actual AArch64 or x86-64 instruction bytes. The two runtime jump relocations target `cx_fail` and `cx_op`. The linker binds those symbols to the C runtime, with the same timer and RSS probe in [rss.c](rss.c) for all variants. No Cox program is translated into C or Rust.

## Rebuild

Start in the `android/native` directory on Linux x86-64. Install a native C11 compiler, GNU Make, Android NDK r28c and Rust 1.101.0. Use the matching Rust toolchain to install both Android targets.

```sh
rustup target add aarch64-linux-android x86_64-linux-android
export ANDROID_NDK_HOME="$HOME/Android/Sdk/ndk/28.2.13676358"
sh build.sh
sha256sum -c SHA256SUMS
cd ..
sh build.sh
```

The manifest records the shipped executables. If you change a workload, toolchain or compiler, review the resulting binaries and refresh the manifest using `sha256sum arm64-v8a/lib*.so x86_64/lib*.so > SHA256SUMS` from this directory. The host tests use the same C timer on Linux. They compare all ten workload outputs and confirm time and RSS marker formats.

```sh
sh check.sh
```

The ARM64 and x86-64 targets differ in instruction encoding and may have very different timings. Emulator checks establish correctness. Use measurements from a physical device for performance decisions.
