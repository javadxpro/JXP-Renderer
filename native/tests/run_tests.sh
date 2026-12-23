#!/usr/bin/env bash
# Runs the JXP-Renderer shim behavioural tests on the build host.
# Usage: make -C native/tests check   (or run directly after `make`)
set -u

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD="$HERE/build"
CFG="$BUILD/state/config.json"

export JXP_REAL_LIBDIR="$BUILD/lib"
export JXP_CONFIG_PATH="$CFG"
# NOTE: LD_PRELOAD must NOT be exported globally — it would leak into the
# helper processes (grep, rm, ...) and make the shim log about them.
PRELOAD="$BUILD/libjxp_renderer.so"

pass=0
fail=0

run_case() {
    local phase="$1" cfg="$2"
    printf '%s' "$cfg" > "$CFG"
    # the harness binary is named "harness", which is what the shim sees as the
    # process/package name — every config below targets "harness".
    out=$(LD_PRELOAD="$PRELOAD" "$BUILD/harness" "$phase" 2>/dev/null)
    if [ $? -eq 0 ] && echo "$out" | grep -q "PASSED"; then
        echo "PASS  $phase"
        pass=$((pass+1))
    else
        echo "FAIL  $phase"
        echo "$out" | sed 's/^/        /'
        fail=$((fail+1))
    fi
}

CFG_HEADER='{"version":1,"global":{"enabled":true,"log_level":0},"defaults":{"frame_pacing":{"enabled":false,"target_fps":60},"resolution_scale":{"enabled":false,"scale":0.75},"postfx":{"enabled":false,"sharpen":0.4}}'

echo "== JXP-Renderer config/JSON unit tests =="
if [ -x "$BUILD/config_test" ]; then
    out=$("$BUILD/config_test" 2>&1)
    if [ $? -eq 0 ]; then
        echo "PASS  config_test"
        pass=$((pass+1))
    else
        echo "FAIL  config_test"
        echo "$out" | sed 's/^/        /'
        fail=$((fail+1))
    fi
fi

echo "== JXP-Renderer shim behavioural tests =="

run_case forward "$CFG_HEADER,\"targets\":{}}"

run_case passthrough "$CFG_HEADER,\"targets\":{\"other.app\":{\"enabled\":true,\"frame_pacing\":{\"enabled\":true,\"target_fps\":30}}}}"

run_case pacing "$CFG_HEADER,\"targets\":{\"harness\":{\"enabled\":true,\"frame_pacing\":{\"enabled\":true,\"target_fps\":50}}}}"

run_case scale "$CFG_HEADER,\"targets\":{\"harness\":{\"enabled\":true,\"resolution_scale\":{\"enabled\":true,\"scale\":0.5}}}}"

run_case clamp "$CFG_HEADER,\"targets\":{\"harness\":{\"enabled\":true,\"resolution_scale\":{\"enabled\":true,\"scale\":0.05}}}}"

run_case disabled "$CFG_HEADER,\"targets\":{\"harness\":{\"enabled\":false,\"frame_pacing\":{\"enabled\":true,\"target_fps\":30},\"resolution_scale\":{\"enabled\":true,\"scale\":0.5}}}}"

run_case reload "$CFG_HEADER,\"targets\":{\"harness\":{\"enabled\":true,\"frame_pacing\":{\"enabled\":true,\"target_fps\":30}}}}"

# broken config: must not crash, must passthrough
printf '{"global": {broken json' > "$CFG"
out=$(LD_PRELOAD="$PRELOAD" "$BUILD/harness" badcfg 2>/dev/null)
if [ $? -eq 0 ] && echo "$out" | grep -q "PASSED"; then
    echo "PASS  badcfg (malformed json)"; pass=$((pass+1))
else
    echo "FAIL  badcfg (malformed json)"; echo "$out" | sed 's/^/        /'; fail=$((fail+1))
fi

# missing config: must not crash, must passthrough
rm -f "$CFG"
out=$(LD_PRELOAD="$PRELOAD" "$BUILD/harness" badcfg 2>/dev/null)
if [ $? -eq 0 ] && echo "$out" | grep -q "PASSED"; then
    echo "PASS  badcfg (missing file)"; pass=$((pass+1))
else
    echo "FAIL  badcfg (missing file)"; echo "$out" | sed 's/^/        /'; fail=$((fail+1))
fi

printf '%s' "$CFG_HEADER,\"targets\":{\"harness\":{\"enabled\":true,\"frame_pacing\":{\"enabled\":true,\"target_fps\":60}}}}" > "$CFG"
out=$(LD_PRELOAD="$PRELOAD" "$BUILD/harness" alldone 2>/dev/null)
if [ $? -eq 0 ] && echo "$out" | grep -q "PASSED"; then
    echo "PASS  alldone"; pass=$((pass+1))
else
    echo "FAIL  alldone"; echo "$out" | sed 's/^/        /'; fail=$((fail+1))
fi

echo "== JXP-Renderer daemon protocol tests =="
if [ -x "$BUILD/jxp-mgr" ] && [ -x "$BUILD/daemon_test" ]; then
    SOCK="jxp_renderer_test_$$"
    DCFG="$BUILD/state/daemon.json"
    printf '{"version":1,"global":{"enabled":true,"log_level":1},"defaults":{},"targets":{}}' > "$DCFG"
    mkdir -p "$BUILD/mod/bin"
    printf '#!/bin/sh\nexit 0\n' > "$BUILD/mod/bin/jxp-inject.sh"
    chmod +x "$BUILD/mod/bin/jxp-inject.sh"

    JXP_NO_INJECT=1 JXP_CONFIG_PATH="$DCFG" JXP_SOCK_NAME="$SOCK" \
        setsid "$BUILD/jxp-mgr" >"$BUILD/daemon.log" 2>&1 </dev/null &
    DPID=$!

    # wait for the socket to come up (max ~2s)
    for _ in 1 2 3 4 5 6 7 8 9 10; do
        if JXP_SOCK_NAME="$SOCK" "$BUILD/daemon_test" "$SOCK" >/dev/null 2>&1; then break; fi
        sleep 0.2
    done

    out=$("$BUILD/daemon_test" "$SOCK" 2>&1)
    rc=$?
    echo "$out" | sed 's/^/  /'
    if [ $rc -eq 0 ]; then
        echo "PASS  daemon protocol"
        pass=$((pass+1))
    else
        echo "FAIL  daemon protocol"
        fail=$((fail+1))
    fi

    kill "$DPID" 2>/dev/null
    wait "$DPID" 2>/dev/null
    # the daemon must also honour SIGTERM
    if kill -0 "$DPID" 2>/dev/null; then
        echo "FAIL  daemon did not exit on SIGTERM"; fail=$((fail+1))
        kill -9 "$DPID" 2>/dev/null
    else
        echo "PASS  daemon exits on SIGTERM"; pass=$((pass+1))
    fi
else
    echo "SKIP  daemon protocol (binaries not built)"
fi

echo "-------------------------------------------"
echo "passed: $pass   failed: $fail"
[ "$fail" -eq 0 ] || exit 1
exit 0
