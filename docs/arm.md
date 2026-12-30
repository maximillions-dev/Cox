# Cox on 64-bit ARM Linux

Run `uname -m` on the target. If it says `aarch64`, use the Linux ARM64
bundle. Its `cox` executable includes both native code generators, the VM and musl. It runs
offline without a separate C library or compiler installation.

From the extracted directory, try a calculation, a stream filter and a file
with embedded tests.

```sh
./cox --version
./cox eval '6 * 7'
printf '2\nbad\n4\n' | ./cox each '(parse_int(it) or continue) * 2'
./cox test examples/shift.cox
./cox run examples/shift.cox -250 < examples/sample.lrc
```

The calculation prints `42`. The filter prints `4` and `8` on separate lines.
The final command moves each timestamp 250 milliseconds earlier.

## Compile a program

`cox run` uses the portable VM. `cox build` emits a standalone Linux
executable for the host CPU by default. Use `--target` to compile for the
other CPU from the same installation.

```sh
./cox build --target arm64 examples/hello.cox -o hello-arm64
./cox build --target x86_64 examples/hello.cox -o hello-x86
./hello-arm64 Motion
```

The last command runs on a Linux ARM64 device. On a Linux x86-64 machine
use `qemu-aarch64 ./hello-arm64 Motion`. Both versions should print
`Hello, Motion!`. To link with a platform runtime, pass `--object` to emit
a relocatable ELF object that exports `cox_entry`.

The [ARM64 runtime](arm64-runtime.md) is included in the compiler.
Rebuilding that runtime is optional.

## Build the static executable

Start at the source root with an unpacked Zig 0.15.2 distribution. Set
`ZIG` to the executable's absolute path, or leave it unset if `zig` is on
your path. For a symlinked installation, set `ZIG_ROOT` to the distribution
directory containing `LICENSE` and `lib/`.

```sh
export ZIG="$HOME/zig/zig"
sh tools/arm.sh
```

The script uses the local Zig toolchain for the C11 build and links musl
statically. It leaves the host compiler untouched. When distributing
`build/arm64/cox`, include the accompanying `LICENSE` and
`THIRD_PARTY_NOTICES.txt`.

## Verify through emulation

With Python 3 and `qemu-aarch64` available, the same script can run
the integration, text, language feature and differential VM tests.

```sh
QEMU=qemu-aarch64 sh tools/arm.sh
```

The tests invoke QEMU directly. They require no system-wide CPU emulation
configuration. Emulated timings and memory use include the emulator and
should stay out of native performance comparisons.


## Test the ARM64 backend

Use the regular host compiler to generate ARM64 executables. The test
suite compares each result against the VM, including exit status and
diagnostics. On an ARM64 Linux host it runs the executables directly.
Other architectures require `qemu-aarch64` on the path or `QEMU` set to
the emulator executable. The optional Zig check also links and runs
relocatable object files.

```sh
python3 tests/arm64.py ./cox
python3 tests/arm64.py ./cox --stress --zig "$ZIG"
```
