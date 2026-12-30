#!/bin/sh
# Build direct Cox objects, the VM and the matching Rust kernels as Android PIE executables.
set -eu
: "${ANDROID_NDK_HOME:?Point ANDROID_NDK_HOME to Android NDK r28c}"
bin="$(cd "$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin" && pwd)"
cd "$(dirname "$0")"
root=${COX_ROOT:-../..}
root=$(cd "$root" && pwd)
src="$root/src"
make -C "$root" NATIVE=1 cox
tmp=$(mktemp -d "$PWD/.native-XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
export TMPDIR="$tmp" LC_ALL=C

# Replace the WebAssembly panic handler with abort(). Keep both kernels verbatim.
cat abort.rs > "$tmp/kernels.rs"
sed -n '/^#\[unsafe(no_mangle)\]/,$p' ../rust/kernels.rs >> "$tmp/kernels.rs"

link() {
    name=$1
    shift
    out="$tmp/$name"
    "$bin/${target}26-clang" -std=c11 -Dmain=bench_program -O2 -Wall -Wextra -fPIE -pie \
        -fstack-protector-strong -D_FORTIFY_SOURCE=2 -ffunction-sections -fdata-sections \
        -Wl,--gc-sections,-z,relro,-z,now,-z,max-page-size=16384,-z,common-page-size=16384 \
        -Wl,--build-id=sha1 -s -o "$out" rss.c "$@"
    "$bin/llvm-readelf" -lW "$out" > "$tmp/headers"
    grep -q '/system/bin/linker64' "$tmp/headers"
    awk '$1 == "LOAD" { count++; if ($NF != "0x4000") bad = 1 }
         END { exit (!count || bad) }' "$tmp/headers"
    "$bin/llvm-readelf" -dW "$out" | grep -q 'FLAGS_1.*PIE'
    mkdir -p "$abi"
    mv "$out" "$abi/$name"
    sha256sum "$abi/$name"
}

build() {
    abi=$1
    target=$2
    arch=$3
    for test in loop array setlist shift; do
        "$root/cox" build --target "$arch" --object "../programs/$test.cox" -o "$tmp/$test.o"
        "$bin/llvm-readelf" -sW "$tmp/$test.o" | grep -q 'cox_entry'
        link "lib$test.so" "$src/entry.c" "$src/runtime.c" "$tmp/$test.o"
    done
    link libcox.so "$src/main.c" "$src/scan.c" "$src/compiler.c" \
        "$src/ir.c" "$src/runtime.c" "$src/vm.c"
    "${RUSTC:-rustc}" --edition=2024 --target "$target" --crate-type=staticlib \
        -C panic=abort -C opt-level=3 -C overflow-checks=yes -C lto=fat \
        -C relocation-model=pic --remap-path-prefix="$tmp=." \
        -o "$tmp/kernels.a" "$tmp/kernels.rs"
    link librust.so rust-main.c "$tmp/kernels.a"
}

build arm64-v8a aarch64-linux-android arm64
build x86_64 x86_64-linux-android x86_64
