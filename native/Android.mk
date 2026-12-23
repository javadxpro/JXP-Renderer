# JXP-Renderer — NDK build (Android.mk / ndk-build)
#
# Produces, per ABI:
#   libjxp_renderer.so   the EGL/Vulkan shim, injected per app as libEGL.so or
#                        libvulkan.so
#   jxp-mgr              the manager daemon          (arm64-v8a only)
#   jxp-ctl              the control CLI              (arm64-v8a only)
#
# The same sources also compile for the host (see native/tests/Makefile) so the
# logic can be exercised without a device.
#
# IMPORTANT — no -D with a string literal anywhere in this file.
#
# A macro such as -DJXP_MODULE_DIR="/data/..." travels through four layers
# (ndk-build -> make -> shell -> preprocessor) and the number of backslashes
# needed differs between plain host make and ndk-build. Getting it wrong fails
# with a baffling "'JXP' undeclared", which is exactly what happened once.
#
# So: JXP_MODULE_DIR lives in src/mgr/paths.h, where a plain #define is
# unambiguous and the host test suite can still override it with -D on a normal
# gcc command line. LOG_TAG is not needed at all — the shim logs through
# JXP_TAG in jxp_common.h.

LOCAL_PATH := $(call my-dir)

# Sources are always listed relative to LOCAL_PATH — ndk-build rejects absolute
# paths here.
JXP_COMMON_SRC := src/common/json.c src/common/config.c

JXP_CFLAGS := -O2 -fvisibility=hidden -Wall -Wextra -Wno-unused-parameter \
              -I$(LOCAL_PATH)/include -I$(LOCAL_PATH)/src/common

# ------------------------------------------------------------------- the shim
include $(CLEAR_VARS)
LOCAL_MODULE          := jxp_renderer
LOCAL_MODULE_FILENAME := libjxp_renderer
LOCAL_SRC_FILES       := src/shim/libjxp_renderer.c \
                         src/shim/vulkan_trampolines.c \
                         $(JXP_COMMON_SRC)
LOCAL_C_INCLUDES      := $(LOCAL_PATH)/include $(LOCAL_PATH)/src/common $(LOCAL_PATH)/src/shim
LOCAL_CFLAGS          := $(JXP_CFLAGS) -fPIC
LOCAL_LDLIBS          := -llog -ldl
# Only the EGL/Vulkan ABI surface plus our diagnostics symbols are exported.
LOCAL_LDFLAGS         := -Wl,--version-script=$(LOCAL_PATH)/shim_exports.map
LOCAL_DISABLE_FORMAT_STRING_CHECKS := true
include $(BUILD_SHARED_LIBRARY)

# ------------------------------------------------------- manager daemon + CLI
# Native executables are only needed on 64-bit (the daemon runs as root on the
# device, and there is no reason to ship a 32-bit copy).
ifeq ($(TARGET_ARCH_ABI),arm64-v8a)

include $(CLEAR_VARS)
LOCAL_MODULE     := jxp-mgr
LOCAL_SRC_FILES  := src/mgr/jxp-mgr.c $(JXP_COMMON_SRC)
LOCAL_C_INCLUDES := $(LOCAL_PATH)/include $(LOCAL_PATH)/src/common $(LOCAL_PATH)/src/mgr
LOCAL_CFLAGS     := $(JXP_CFLAGS)
LOCAL_LDLIBS     := -llog
include $(BUILD_EXECUTABLE)

include $(CLEAR_VARS)
LOCAL_MODULE     := jxp-ctl
LOCAL_SRC_FILES  := src/mgr/jxp-ctl.c
LOCAL_C_INCLUDES := $(LOCAL_PATH)/include
LOCAL_CFLAGS     := $(JXP_CFLAGS)
LOCAL_LDLIBS     := -llog
include $(BUILD_EXECUTABLE)

endif # arm64-v8a
