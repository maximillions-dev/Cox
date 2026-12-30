#!/bin/sh
# Local-only build. No Gradle, network access, passwords or key files in source.
set -eu
cd "$(dirname "$0")"
: "${ANDROID_HOME:?Point ANDROID_HOME at an SDK with platform 35 and build-tools 35.0.0}"
PATH="$ANDROID_HOME/build-tools/${BUILD_TOOLS:-35.0.0}:$PATH"
jar="$ANDROID_HOME/platforms/android-35/android.jar"
key="${BENCH_KEY:-$PWD/.signing/bench.p12}"
(cd native && sha256sum -c SHA256SUMS)
mkdir -p build
tmp=$(mktemp -d "$PWD/build/assemble-XXXXXX")
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/gen" "$tmp/classes" "$tmp/dex"
python3 tools/pack.py
aapt2 compile --dir res -o "$tmp/res.zip"
aapt2 link -I "$jar" --manifest AndroidManifest.xml -A build/assets --java "$tmp/gen" -o "$tmp/base.apk" "$tmp/res.zip"
javac -source 8 -target 8 -Xlint:-options -encoding UTF-8 -classpath "$jar" \
    -d "$tmp/classes" $(find src "$tmp/gen" -name '*.java')
d8 --min-api 26 --release --lib "$jar" --output "$tmp/dex" $(find "$tmp/classes" -name '*.class')
zip -qj "$tmp/base.apk" "$tmp/dex/classes.dex"
mkdir "$tmp/lib"
cp -R native/arm64-v8a native/x86_64 "$tmp/lib/"
(cd "$tmp" && zip -q base.apk lib/*/lib*.so)
zipalign -f -P 16 4 "$tmp/base.apk" "$tmp/aligned.apk"
if [ ! -e "$key" ]; then
    umask 077
    mkdir -p "$(dirname "$key")"
    python3 -c 'import secrets; print(secrets.token_hex(24))' > "$key.pass"
    keytool -genkeypair -keystore "$key" -storetype PKCS12 -alias bench \
      -storepass:file "$key.pass" -dname "CN=Cox Bench Demo" \
      -keyalg RSA -keysize 3072 -validity 10000
fi
apk=build/Cox-Bench.apk
apksigner sign --ks "$key" --ks-key-alias bench --ks-pass "file:$key.pass" \
    --v4-signing-enabled false --out "$tmp/app.apk" "$tmp/aligned.apk"
apksigner verify --verbose --print-certs "$tmp/app.apk"
zipalign -c -P 16 4 "$tmp/app.apk"
mv "$tmp/app.apk" "$apk"
chmod 644 "$apk"
wc -c "$apk"
