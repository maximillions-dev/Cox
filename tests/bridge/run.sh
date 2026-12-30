#!/bin/sh
# Linux x86-64 or ARM64, JDK, kotlinc, Python 3 and a C compiler.
# From the project root, run JAVA_HOME=/path/to/jdk sh tests/bridge/run.sh
set -eu
: "${JAVA_HOME:?Set JAVA_HOME to the root of a JDK}"
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
if [ -z "${COX:-}" ]; then
    make NATIVE=1 cox
    COX="$root/cox"
fi
python3 tests/bridge/negative.py "$COX"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/cox-jni.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
# Exercise a multi-word compiler command by default, preserving caller overrides.
CC="${CC-cc -Wall}" python3 bridge/kotlin.py tests/bridge/math.cox --compiler "$COX" \
    --package dev.cox.test --module MathCases --library cases --target host --out "$tmp"
"${KOTLINC:-kotlinc}" "$tmp/kotlin/MathCases.kt" tests/bridge/Integration.kt \
    -include-runtime -d "$tmp/tests.jar"

# HotSpot can warn about JNI misuse and still exit successfully.
if ! "$JAVA_HOME/bin/java" -Xcheck:jni -Djava.library.path="$tmp/jniLibs/host" \
    -jar "$tmp/tests.jar" >"$tmp/log" 2>&1; then
    cat "$tmp/log" >&2
    exit 1
fi
cat "$tmp/log"
if grep -Ei 'warning.*(JNI|native method)' "$tmp/log" >&2; then
    exit 1
fi
grep -Fxq 'Cox Kotlin/JNI integration passed' "$tmp/log"
