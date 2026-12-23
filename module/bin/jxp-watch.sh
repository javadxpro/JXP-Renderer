#!/system/bin/sh
# jxp-watch.sh — keep the injection alive across app updates.
#
# Android recreates an app's nativeLibraryDir whenever the package is updated
# or reinstalled, which silently removes the injected shim. This watcher
# re-injects enabled targets when that happens, and at a slow interval in
# general, so an update never leaves a target unprotected until the next boot.
#
# Runs in the background from service.sh (nohup, root).

JXP_SELF="$0"
. "${0%/*}/jxp-env.sh" 2>/dev/null || {
    MODDIR=${0%/*}/..
    JXP_LOG_DIR=/data/local/tmp/jxp_renderer
    JXP_INJECT="$MODDIR/bin/jxp-inject.sh"
    JXP_CTL="$MODDIR/bin/jxp-ctl"
}

LOG="${JXP_LOG_DIR:-/data/local/tmp/jxp_renderer}/watch.log"
INTERVAL="${JXP_WATCH_INTERVAL:-90}"     # seconds between periodic re-checks
mkdir -p "${JXP_LOG_DIR:-/data/local/tmp/jxp_renderer}"

log() { echo "$(date '+%Y-%m-%d %H:%M:%S') $*" >> "$LOG"; }

log "watcher started (interval ${INTERVAL}s)"

# Returns 0 when the package still has our shim installed.
shim_present() {
    _pkg="$1"
    _dir=$(dumpsys package "$_pkg" 2>/dev/null | sed -n 's/.*legacyNativeLibraryDir=//p' | head -n1)
    [ -n "$_dir" ] || return 1
    [ -d "$_dir/lib" ] && _dir="$_dir/lib"
    [ -d "$_dir/arm64" ] && _dir="$_dir/arm64"
    # our shim is recognisable by the JXP version string it exports
    [ -f "$_dir/libEGL.so" ] || return 1
    grep -q "jxp_shim_version" "$_dir/libEGL.so" 2>/dev/null
}

# Re-inject every enabled target that lost its shim.
check_targets() {
    [ -f "${JXP_CONFIG:-/data/local/tmp/jxp_renderer/config.json}" ] || return 0
    _pkgs=$(tr ',' '\n' < "${JXP_CONFIG:-/data/local/tmp/jxp_renderer/config.json}" \
            | grep -o '"[A-Za-z][A-Za-z0-9_.]*\.[A-Za-z0-9_.]*":{' | sed 's/[":{]//g')
    for _p in $_pkgs; do
        [ -n "$_p" ] || continue
        # skip targets the user disabled
        grep -q "\"$_p\":{\"enabled\":false" "${JXP_CONFIG:-/data/local/tmp/jxp_renderer/config.json}" 2>/dev/null && continue
        if ! shim_present "$_p"; then
            log "shim missing for $_p (app updated?) -> re-injecting"
            sh "$JXP_INJECT" "$_p" >> "$LOG" 2>&1
        fi
    done
}

# The package manager also tells us directly about updates; `pm` dumpsys is
# cheap enough to poll, so we combine both signals.
last_pkg_dump=""
while :; do
    # react quickly to package changes by watching the mtimes of the app dirs
    cur=""
    for d in /data/app/*/base.apk /data/app/*/*/base.apk; do
        [ -f "$d" ] && cur="$cur $(stat -c '%Y' "$d" 2>/dev/null)"
    done
    if [ "$cur" != "$last_pkg_dump" ] && [ -n "$last_pkg_dump" ]; then
        log "package change detected, re-checking targets"
        check_targets
    fi
    last_pkg_dump="$cur"
    sleep "$INTERVAL"
    check_targets
done
