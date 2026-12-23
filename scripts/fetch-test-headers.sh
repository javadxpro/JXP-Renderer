#!/usr/bin/env bash
# Ensure the vendored Khronos/Android headers used by the host test suite are
# present. They ARE committed in native/tests/sysroot; this script is only a
# fallback for the case where that directory is missing (shallow export, manual
# deletion) — it fetches the same upstream sources.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
SYSROOT="$ROOT/native/tests/sysroot"

if [ -f "$SYSROOT/EGL/egl.h" ] && [ -f "$SYSROOT/vulkan/vulkan_core.h" ] && [ -f "$SYSROOT/GLES3/gl3.h" ]; then
    echo "test headers present in $SYSROOT"
    exit 0
fi

echo "test headers missing — fetching from upstream"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

fetch() { # <repo> <ref> <dest>
    curl -sSL --fail -o "$TMP/x.tgz" "https://codeload.github.com/$1/tar.gz/refs/heads/$2"
    tar xzf "$TMP/x.tgz" -C "$TMP"
    mv "$TMP/$(basename "$1")-$2" "$3"
}

mkdir -p "$SYSROOT"/{EGL,KHR,GLES3,vulkan,vk_video,android}

fetch KhronosGroup/Vulkan-Headers   main "$TMP/vk"
cp "$TMP/vk"/include/vulkan/*.h   "$SYSROOT/vulkan/"
cp "$TMP/vk"/include/vk_video/*.h "$SYSROOT/vk_video/"

fetch KhronosGroup/OpenGL-Registry main "$TMP/gl"
cp "$TMP/gl"/api/GLES3/gl3.h "$TMP/gl"/api/GLES3/gl3platform.h "$TMP/gl"/api/GLES3/gl31.h "$TMP/gl"/api/GLES3/gl32.h "$SYSROOT/GLES3/"

fetch LineageOS/android_frameworks_native lineage-24.0 "$TMP/fwn"
cp "$TMP/fwn"/opengl/include/EGL/*.h "$SYSROOT/EGL/"
cp "$TMP/fwn"/opengl/include/KHR/*.h "$SYSROOT/KHR/"
cp "$TMP/fwn"/include/android/window.h \
   "$TMP/fwn"/libs/nativewindow/include/android/native_window.h \
   "$TMP/fwn"/libs/arect/include/android/rect.h "$SYSROOT/android/"

echo "test headers installed in $SYSROOT"
