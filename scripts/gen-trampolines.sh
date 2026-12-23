#!/usr/bin/env bash
# Generate the C trampolines that forward the untouched EGL/Vulkan ABI surface
# to the real system driver. Run before every build (output is committed too).
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
NATIVE="$(cd "$HERE/../native" && pwd)"

GEN="$NATIVE/tools/gen_trampolines.py"
SHIM="$NATIVE/src/shim"

python3 "$GEN" "$NATIVE/tools/egl_exports.txt" \
        "$SHIM/gen_egl.inc" jxp_resolve_egl \
        "eglSwapBuffers,eglCreateWindowSurface,eglCreateContext,eglGetProcAddress"

python3 "$GEN" "$NATIVE/tools/vulkan_exports.txt" \
        "$SHIM/gen_vulkan.inc" jxp_resolve_vk \
        "vkGetInstanceProcAddr,vkGetDeviceProcAddr"

echo "trampolines regenerated in $SHIM"
