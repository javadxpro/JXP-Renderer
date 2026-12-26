#!/usr/bin/env bash
# Build JXP-Renderer: generate trampolines, compile the native binaries with the
# NDK (if available) and assemble the flashable Magisk module zip.
#
#   scripts/build.sh              full build (NDK + zip)
#   scripts/build.sh --zip-only   skip compilation, just repackage
#   scripts/build.sh --host       host-only build + tests (no NDK needed)
#
# Requires: bash, python3, zip. NDK via ANDROID_NDK_HOME / ANDROID_NDK_ROOT, or
# a `ndk-build` on PATH. Without an NDK the script still produces a zip that
# contains everything except the compiled binaries (useful for dry runs).
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
NATIVE="$ROOT/native"
MODULE="$ROOT/module"
DIST="$ROOT/dist"

MODE="full"
case "${1:-}" in
  --zip-only) MODE="zip" ;;
  --host)     MODE="host" ;;
  "")         MODE="full" ;;
  *) echo "unknown option: $1"; exit 2 ;;
esac

VERSION=$(grep -E '^version=' "$MODULE/module.prop" | head -1 | cut -d= -f2)
VERSION_CODE=$(grep -E '^versionCode=' "$MODULE/module.prop" | head -1 | cut -d= -f2)
[ -n "$VERSION" ] || VERSION="v0.0.0"

echo "== JXP-Renderer build $VERSION (code $VERSION_CODE) =="

# --------------------------------------------------------------- host checks
echo "-- regenerating trampolines + export map"
bash "$HERE/gen-trampolines.sh"
python3 "$NATIVE/tools/gen_exports_map.py" "$NATIVE/shim_exports.map"

if [ "$MODE" = "host" ]; then
  echo "-- host build + behavioural tests"
  make -C "$NATIVE/tests" clean >/dev/null
  make -C "$NATIVE/tests" check
  echo "== host build OK =="
  exit 0
fi

# ---------------------------------------------------------------- ndk build
NDK_BIN=""
for c in "${ANDROID_NDK_HOME:-}" "${ANDROID_NDK_ROOT:-}" "${ANDROID_NDK:-}"; do
  if [ -n "$c" ] && [ -x "$c/ndk-build" ]; then NDK_BIN="$c/ndk-build"; break; fi
  if [ -n "$c" ] && [ -x "$c/build/ndk-build" ]; then NDK_BIN="$c/build/ndk-build"; break; fi
done
if [ -z "$NDK_BIN" ] && command -v ndk-build >/dev/null 2>&1; then
  NDK_BIN="$(command -v ndk-build)"
fi

rm -rf "$MODULE/system" "$MODULE/bin/jxp-mgr" "$MODULE/bin/jxp-ctl"
mkdir -p "$MODULE/system/lib64" "$MODULE/system/lib" "$MODULE/bin"

if [ "$MODE" = "full" ] && [ -n "$NDK_BIN" ]; then
  echo "-- ndk-build ($NDK_BIN)"
  BUILD_DIR="$NATIVE/build/ndk"
  rm -rf "$BUILD_DIR"
  echo "   NDK_PROJECT_PATH=$NATIVE"
  echo "   APP_BUILD_SCRIPT=$NATIVE/Android.mk"
  echo "   NDK_APPLICATION_MK=$NATIVE/Application.mk"
  set +e
  "$NDK_BIN" V=1 NDK_PROJECT_PATH="$NATIVE" NDK_OUT="$BUILD_DIR/obj" NDK_LIBS_OUT="$BUILD_DIR/libs" \
             NDK_APPLICATION_MK="$NATIVE/Application.mk" \
             APP_BUILD_SCRIPT="$NATIVE/Android.mk" -j"$(nproc 2>/dev/null || echo 2)" all
  NDK_RC=$?
  set -e
  if [ $NDK_RC -ne 0 ]; then
    echo "!! ndk-build failed with exit code $NDK_RC"
    echo "!! contents of $BUILD_DIR (if any):"
    find "$BUILD_DIR" -maxdepth 3 2>/dev/null | head -40
    exit $NDK_RC
  fi
  echo "   ndk-build OK"

  echo "   produced:"
  find "$BUILD_DIR/libs" -type f 2>/dev/null | sed 's/^/     /'
  for abi in arm64-v8a armeabi-v7a; do
    case "$abi" in
      arm64-v8a)  dest="$MODULE/system/lib64" ;;
      armeabi-v7a) dest="$MODULE/system/lib" ;;
    esac
    if [ -f "$BUILD_DIR/libs/$abi/libjxp_renderer.so" ]; then
      cp -f "$BUILD_DIR/libs/$abi/libjxp_renderer.so" "$dest/libjxp_renderer.so"
      echo "   shim -> $dest/libjxp_renderer.so"
    fi
    if [ "$abi" = "arm64-v8a" ]; then
      [ -f "$BUILD_DIR/libs/$abi/jxp-mgr" ] && cp -f "$BUILD_DIR/libs/$abi/jxp-mgr" "$MODULE/bin/jxp-mgr"
      [ -f "$BUILD_DIR/libs/$abi/jxp-ctl" ] && cp -f "$BUILD_DIR/libs/$abi/jxp-ctl" "$MODULE/bin/jxp-ctl"
    fi
  done
  chmod 0755 "$MODULE/bin/jxp-mgr" "$MODULE/bin/jxp-ctl" 2>/dev/null || true
elif [ "$MODE" = "full" ]; then
  echo "!! no NDK found (set ANDROID_NDK_HOME). Building a zip WITHOUT binaries."
  echo "!! this zip is NOT flashable — it is only useful for packaging checks."
  MISSING_BINARIES=1
fi

# A module zip without the compiled binaries cannot work on a device. Refuse to
# pretend otherwise unless the caller explicitly asked for a dry run.
if [ "${MISSING_BINARIES:-0}" = "1" ] && [ "${JXP_ALLOW_NO_BINARIES:-0}" != "1" ]; then
  echo
  echo "ERROR: refusing to package a module without native binaries."
  echo "       Set ANDROID_NDK_HOME (or pass --zip-only on purpose)."
  echo "       Set JXP_ALLOW_NO_BINARIES=1 to override."
  exit 3
fi

if [ "$MODE" = "full" ]; then
  for f in "$MODULE/system/lib64/libjxp_renderer.so" "$MODULE/bin/jxp-mgr" "$MODULE/bin/jxp-ctl"; do
    if [ ! -f "$f" ]; then
      echo "ERROR: expected build output missing: $f"
      exit 4
    fi
  done
fi

# ------------------------------------------------------------------- zip
echo "-- packaging"
rm -rf "$DIST"
mkdir -p "$DIST"
ZIP="$DIST/JXP-Renderer-$VERSION.zip"

# executable bits inside the zip matter for Magisk's installer
find "$MODULE" -name '*.sh' -exec chmod 0755 {} +
[ -f "$MODULE/bin/jxp" ] && chmod 0755 "$MODULE/bin/jxp"
[ -f "$MODULE/bin/jxp-mgr" ] && chmod 0755 "$MODULE/bin/jxp-mgr"
[ -f "$MODULE/bin/jxp-ctl" ] && chmod 0755 "$MODULE/bin/jxp-ctl"

( cd "$MODULE" && zip -qr9 "$ZIP" . -x '.DS_Store' -x '*.bak' )

echo
echo "== module contents =="
unzip -l "$ZIP"
echo
echo "== built: $ZIP =="
