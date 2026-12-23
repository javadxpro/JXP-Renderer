# JXP-Renderer — NDK build (Android.mk / ndk-build)
#
# Builds:
#   libjxp_renderer.so   -> the EGL/Vulkan shim (injected per app as libEGL.so
#                           / libvulkan.so). Built once per ABI.
#   jxp-mgr, jxp-ctl     -> native manager daemon + control CLI.
#
# The very same sources compile for x86_64 host (see Makefile) so the logic can
# be unit-tested without a device.

LOCAL_PATH := $(call my-dir)
JXP_ROOT   := $(LOCAL_PATH)

JXP_COMMON_SRC := \
    $(JXP_ROOT)/src/common/json.c \
    $(JXP_ROOT)/src/common/config.c

JXP_CFLAGS := -O2 -fvisibility=hidden -Wall -Wextra -Wno-unused-parameter \
              -I$(JXP_ROOT)/include -I$(JXP_ROOT)/src/common

# ---------------------------------------------------------------- shim module
include $(CLEAR_VARS)
LOCAL_MODULE           := jxp_renderer
LOCAL_MODULE_FILENAME  := libjxp_renderer
LOCAL_SRC_FILES        := src/shim/libjxp_renderer.c src/shim/vulkan_trampolines.c $(JXP_COMMON_SRC:$(JXP_ROOT)/%=%)
LOCAL_C_INCLUDES       := $(JXP_ROOT)/include $(JXP_ROOT)/src/common $(JXP_ROOT)/src/shim
LOCAL_CFLAGS          := $(JXP_CFLAGS) -fPIC -DLOG_TAG=\\\"JXP-Renderer\\\"
LOCAL_LDLIBS           := -llog -ldl
LOCAL_LDFLAGS          := -Wl,--version-script=$(JXP_ROOT)/shim_exports.map
LOCAL_DISABLE_FORMAT_STRING_CHECKS := true
# Note on the quoting above. The macro passes through three layers:
#   .mk file -> make -> shell -> preprocessor
# Three backslashes before each quote is the only spelling that
# survives all three and arrives at the preprocessor as a string
# literal. One or two produce "'JXP' undeclared" because the shell
# strips the quotes. scripts/check-ndk-flags.py verifies this.
include $(BUILD_SHARED_LIBRARY)

# ---------------------------------------------------------------- manager daemon
include $(CLEAR_VARS)
LOCAL_MODULE      := jxp-mgr
LOCAL_SRC_FILES   := src/mgr/jxp-mgr.c $(JXP_COMMON_SRC:$(JXP_ROOT)/%=%)
LOCAL_C_INCLUDES  := $(JXP_ROOT)/include $(JXP_ROOT)/src/common $(JXP_ROOT)/src/mgr
LOCAL_CFLAGS     := $(JXP_CFLAGS) -DJXP_MODULE_DIR=\\\"/data/adb/modules/jxp_renderer\\\"
LOCAL_LDLIBS      := -llog
LOCAL_FORCE_STATIC_EXECUTABLE := false
include $(BUILD_EXECUTABLE)

# ---------------------------------------------------------------- control CLI
include $(CLEAR_VARS)
LOCAL_MODULE      := jxp-ctl
LOCAL_SRC_FILES   := src/mgr/jxp-ctl.c
LOCAL_C_INCLUDES  := $(JXP_ROOT)/include
LOCAL_CFLAGS      := $(JXP_CFLAGS)
LOCAL_LDLIBS      := -llog
include $(BUILD_EXECUTABLE)
