#!/bin/sh
# Exercise every benchmark case on Linux, without Android Studio.
set -eu
cd "$(dirname "$0")"
root=$(cd "${COX_ROOT:-../..}" && pwd)
src="$root/src"
make -C "$root" NATIVE=1 cox
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc=${CC:-cc}
case "$(uname -m)" in
    x86_64) arch=x86_64 ;;
    aarch64) arch=arm64 ;;
    *) echo "Need x86-64 or AArch64 Linux" >&2; exit 1 ;;
esac

cat abort.rs > "$tmp/kernels.rs"
sed -n '/^#\[unsafe(no_mangle)\]/,$p' ../rust/kernels.rs >> "$tmp/kernels.rs"
"${RUSTC:-rustc}" --edition=2024 --crate-type=staticlib -C panic=abort \
    -C opt-level=3 -C overflow-checks=yes -C lto=fat -C relocation-model=pic \
    -o "$tmp/kernels.a" "$tmp/kernels.rs"
link_case() {
    name=$1
    shift
    "$cc" -std=c11 -O2 -Dmain=bench_program -o "$tmp/$name" rss.c "$@"
}
for app in loop array setlist shift; do
    "$root/cox" build --target "$arch" --object "../programs/$app.cox" -o "$tmp/$app.o"
    link_case "$app" "$src/runtime.c" "$src/entry.c" "$tmp/$app.o"
done
link_case cox "$src/main.c" "$src/compiler.c" "$src/scan.c" "$src/runtime.c" "$src/ir.c" "$src/vm.c"
link_case rust rust-main.c "$tmp/kernels.a"
python3 ../tools/pack.py
python3 ../tests/workloads.py "$tmp"
