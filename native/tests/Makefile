# JXP-Renderer — host-side test suite (no NDK required).
#
#   make check          build everything and run all behavioural tests
#   make clean
#
# The shim itself is compiled for the host with a stub <android/log.h>, then
# loaded into a harness process with LD_PRELOAD while a fake libEGL.so and
# libandroid.so stand in for the real driver.

HERE    := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
NATIVE  := $(abspath $(HERE)/..)
ROOT    := $(abspath $(NATIVE)/..)
BUILD   := $(HERE)/build

CC      ?= gcc
CFLAGS  := -std=gnu11 -O1 -g -Wall -Wno-unused-parameter -fPIC
INCS    := -I$(NATIVE)/include -I$(NATIVE)/src/common -I$(NATIVE)/src/shim \
           -I$(HERE)/sysroot -I$(HERE)

SHIM_SRC := $(NATIVE)/src/shim/libjxp_renderer.c \
            $(NATIVE)/src/shim/vulkan_trampolines.c \
            $(NATIVE)/src/common/json.c \
            $(NATIVE)/src/common/config.c

.PHONY: all check clean trampolines

all: $(BUILD)/libjxp_renderer.so $(BUILD)/lib/libEGL.so $(BUILD)/lib/libandroid.so $(BUILD)/harness $(BUILD)/config_test

$(BUILD):
	@mkdir -p $(BUILD)/lib $(BUILD)/state
	@test -f $(HERE)/sysroot/EGL/egl.h || (echo "test headers missing — running scripts/fetch-test-headers.sh"; bash $(ROOT)/scripts/fetch-test-headers.sh)

# The generated .inc files are committed, so this is a no-op unless the export
# lists changed.
trampolines:
	@bash $(ROOT)/scripts/gen-trampolines.sh

$(BUILD)/libjxp_renderer.so: $(SHIM_SRC) $(NATIVE)/shim_exports.map | $(BUILD)
	$(CC) $(CFLAGS) -D__ANDROID__ -DLOG_TAG='"JXP-Renderer"' $(INCS) \
	    -c $(NATIVE)/src/shim/libjxp_renderer.c       -o $(BUILD)/libjxp_renderer.o
	$(CC) $(CFLAGS) -D__ANDROID__ -DLOG_TAG='"JXP-Renderer"' $(INCS) \
	    -c $(NATIVE)/src/shim/vulkan_trampolines.c    -o $(BUILD)/vulkan_trampolines.o
	$(CC) $(CFLAGS) $(INCS) -c $(NATIVE)/src/common/json.c   -o $(BUILD)/json.o
	$(CC) $(CFLAGS) $(INCS) -c $(NATIVE)/src/common/config.c -o $(BUILD)/config.o
	$(CC) $(CFLAGS) -c $(HERE)/log_stub.c -o $(BUILD)/log_stub.o
	$(CC) -shared -o $@ $(BUILD)/libjxp_renderer.o $(BUILD)/vulkan_trampolines.o \
	    $(BUILD)/json.o $(BUILD)/config.o $(BUILD)/log_stub.o \
	    -ldl -Wl,--version-script=$(NATIVE)/shim_exports.map

$(BUILD)/lib/libEGL.so: $(HERE)/fake_driver.c | $(BUILD)
	$(CC) $(CFLAGS) -I$(HERE)/sysroot -shared -o $@ $<

$(BUILD)/lib/libandroid.so: $(HERE)/fake_driver.c | $(BUILD)
	$(CC) $(CFLAGS) -I$(HERE)/sysroot -shared -o $@ $<

$(BUILD)/config_test: $(HERE)/config_test.c $(NATIVE)/src/common/json.c $(NATIVE)/src/common/config.c | $(BUILD)
	$(CC) $(CFLAGS) -I$(NATIVE)/include -I$(NATIVE)/src/common -o $@ \
	    $(HERE)/config_test.c $(NATIVE)/src/common/json.c $(NATIVE)/src/common/config.c

$(BUILD)/harness: $(HERE)/shim_test.c | $(BUILD)
	$(CC) $(CFLAGS) -I$(HERE)/sysroot -I$(NATIVE)/include -o $@ $< \
	    -L$(BUILD)/lib -l:libEGL.so -l:libandroid.so -ldl -Wl,-rpath,$(BUILD)/lib

check: all
	@bash $(HERE)/run_tests.sh

clean:
	@rm -rf $(BUILD)
