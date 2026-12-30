#!/bin/sh
# Build the same C CLI as "make NATIVE=0" for a Web Worker.
set -eu
cd "$(dirname "$0")/.."
sdk=${WASI_SDK_PATH:-/opt/wasi-sdk}
clang="$sdk/bin/clang"
if [ ! -x "$clang" ]; then
    echo "Set WASI_SDK_PATH to a WASI SDK installation (tested with SDK 35)." >&2
    exit 1
fi

out=${1:-build/web}
mkdir -p "$out"
tmp=$(mktemp -d "$out/.wasm-XXXXXX")
trap 'rm -rf "$tmp"' EXIT
"$clang" --target=wasm32-wasip1 -Oz -flto -std=c11 -Wall -Wextra -Wpedantic \
    -Wl,--strip-all -Wl,--stack-first -Wl,-z,stack-size=2097152 \
    -Wl,--max-memory=67108864 -Isrc \
    src/main.c src/scan.c src/compiler.c src/ir.c src/vm.c src/runtime.c \
    -o "$tmp/cox.wasm"

python3 - "$tmp" <<'PY'
import base64
from pathlib import Path
import sys

tmp = Path(sys.argv[1])
binary = base64.b64encode((tmp / 'cox.wasm').read_bytes()).decode('ascii')
js = Path('web/wasm/host.js').read_text(encoding='utf-8')
assert js.count('__WASM_BASE64__') == 1
with (tmp / 'engine.js').open('w', encoding='utf-8', newline='\n') as f:
    for path in ['LICENSE', 'web/wasm/THIRD_PARTY.txt']:
        for line in Path(path).read_text(encoding='utf-8').splitlines():
            f.write('// ' + line + '\n')
    f.write(js.replace('__WASM_BASE64__', binary))
PY
mv "$tmp/cox.wasm" "$out/cox.wasm"
mv "$tmp/engine.js" "$out/engine.js"
