#!/bin/sh
# Build the dual-target compiler as one AArch64 Linux executable.
set -eu
cd "$(dirname "$0")/.."

if ! zig=$(command -v "${ZIG:-zig}"); then
    echo "Set ZIG to the Zig executable (tested with 0.15.2)." >&2
    exit 1
fi
root=${ZIG_ROOT:-$(dirname "$zig")}
if [ ! -r "$root/LICENSE" ] || [ ! -r "$root/lib/libc/musl/COPYRIGHT" ]; then
    echo "Set ZIG_ROOT to the extracted Zig distribution to include the license notices." >&2
    exit 1
fi

out=build/arm64
mkdir -p "$out"
"$zig" cc -target aarch64-linux-musl -static -std=c11 -Wall -Wextra -Wpedantic \
    -Oz -s -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -fno-unwind-tables -fno-asynchronous-unwind-tables -Isrc \
    -DCOX_NATIVE src/native.c src/arm64.c src/object.c src/main.c src/scan.c src/compiler.c src/ir.c src/vm.c src/runtime.c -o "$out/cox"
cp LICENSE "$out/LICENSE"
{
    cat "$root/LICENSE"
    printf '\n'
    cat "$root/lib/libc/musl/COPYRIGHT"
} > "$out/THIRD_PARTY_NOTICES.txt"

# Optionally run ARM64 and VM suites through QEMU without registering a system handler.
if [ -n "${QEMU:-}" ]; then
    # The native suite builds with an empty PATH to catch tool dependencies.
    QEMU=$(command -v "$QEMU") || { echo "Cannot find qemu-aarch64." >&2; exit 1; }
    case "$QEMU" in /*) ;; *) QEMU="$PWD/$QEMU" ;; esac
    COX_ARM64="$PWD/$out/cox"
    export QEMU COX_ARM64
    runner=$(mktemp "$out/runner.XXXXXX")
    trap 'rm -f "$runner"' EXIT
    cat > "$runner" <<'EOF'
#!/bin/sh
exec "$QEMU" "$COX_ARM64" "$@"
EOF
    chmod +x "$runner"
    "$runner" --version
    python3 tests/arm64.py "$runner"
    for suite in text_extra features generative; do
        python3 "tests/$suite.py" "$runner" --vm-only
    done
fi
