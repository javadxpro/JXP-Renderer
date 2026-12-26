#!/usr/bin/env bash
# build-apk.sh — build the JXP Manager APK without Gradle.
#
#   ANDROID_HOME=/path/to/sdk scripts/build-apk.sh
#
# Pipeline: aapt2 (resources) -> javac -> d8 -> zip -> zipalign -> apksigner.
# Signing uses the committed scripts/jxp-keystore.p12 so successive builds
# install over each other. That keystore is deliberately NOT secret — it only
# proves the APK came from this repository. Regenerate it for your own fork:
#   keytool -genkeypair -storetype PKCS12 -keystore scripts/jxp-keystore.p12 \
#     -alias jxp -keyalg RSA -keysize 2048 -validity 10950 -storepass <pass> \
#     -dname "CN=JXP Manager,O=JXP,C=GB"
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
: "${ANDROID_HOME:?set ANDROID_HOME to an Android SDK directory}"
PLATFORM="${ANDROID_PLATFORM:-$ANDROID_HOME/platforms/android-34}"
JAR="$PLATFORM/android.jar"
[ -f "$JAR" ] || { echo "ERROR: $JAR missing (install platforms;android-34)" >&2; exit 2; }

BT="${ANDROID_BUILD_TOOLS:-$(ls -d "$ANDROID_HOME"/build-tools/* 2>/dev/null | sort -V | tail -1)}"
[ -n "$BT" ] && [ -x "$BT/aapt2" ] || { echo "ERROR: no build-tools under $ANDROID_HOME" >&2; exit 2; }
echo "build-tools: $BT"

: "${JAVA_HOME:?set JAVA_HOME (JDK 17 works)}"
VER="$(sed -n 's/.*versionName="\([^"]*\)".*/\1/p' "$ROOT/apk/AndroidManifest.xml" | head -1)"
OUT="$ROOT/dist/JXP-Manager-$VER.apk"
mkdir -p "$ROOT/dist"

BUILD="$ROOT/build/apk"
rm -rf "$BUILD"
mkdir -p "$BUILD/gen" "$BUILD/classes" "$BUILD/dex"

echo "--- aapt2: resources ---"
"$BT/aapt2" compile --dir "$ROOT/apk/res" -o "$BUILD/res.zip"
"$BT/aapt2" link \
  -o "$BUILD/base.apk" \
  -I "$JAR" \
  --manifest "$ROOT/apk/AndroidManifest.xml" \
  --java "$BUILD/gen" \
  --auto-add-overlay \
  "$BUILD/res.zip"

echo "--- javac ---"
find "$ROOT/apk/java" "$BUILD/gen" -name '*.java' > "$BUILD/sources.txt"
"$JAVA_HOME/bin/javac" -encoding UTF-8 -classpath "$JAR" -d "$BUILD/classes" @"$BUILD/sources.txt"

echo "--- d8 (dex) ---"
find "$BUILD/classes" -name '*.class' > "$BUILD/classes.txt"
"$BT/d8" --release --lib "$JAR" --min-api 26 --output "$BUILD/dex" @"$BUILD/classes.txt"

echo "--- package ---"
( cd "$BUILD" && zip -qj base.apk dex/classes.dex )
"$BT/zipalign" -f 4 "$BUILD/base.apk" "$BUILD/aligned.apk"

echo "--- sign ---"
KS="$ROOT/scripts/jxp-keystore.p12"
[ -f "$KS" ] || { echo "ERROR: $KS missing — see the header of this script" >&2; exit 2; }
"$BT/apksigner" sign \
  --ks "$KS" --ks-key-alias jxp --ks-pass pass:jxpmanager --ks-type PKCS12 \
  --out "$OUT" "$BUILD/aligned.apk"

"$BT/apksigner" verify --print-certs "$OUT"
echo "--- badging ---"
"$BT/aapt" dump badging "$OUT" | grep -E "^package|sdkVersion|targetSdkVersion|application-label:" || true
ls -l "$OUT"
echo "APK written: $OUT"
