# Shared bootstrap for the JXP-Renderer shell scripts.
#
# Resolves MODDIR robustly regardless of how the calling script was invoked:
#   * absolute path            /data/adb/modules/jxp_renderer/bin/jxp
#   * relative with directory  sh ./bin/jxp   /   sh modtest/bin/jxp
#   * from inside bin/         sh ./jxp
#   * sourced                  . .../jxp-env.sh
#   * PATH lookup              su -c 'jxp status'
#
# The old `${0%/*}/..` idiom breaks for several of these, which is exactly how
# the CLI is normally used on a device.

jxp_resolve_moddir() {
    _jxp_self="$1"
    _jxp_dir=""

    case "$_jxp_self" in
        /*)
            # absolute path
            _jxp_dir="${_jxp_self%/*}"
            ;;
        */*)
            # relative path with a directory component: resolve against cwd
            _jxp_dir="$(cd "$(pwd)/${_jxp_self%/*}" 2>/dev/null && pwd)"
            ;;
        *)
            # bare name: locate on PATH, else assume the caller's cwd
            _jxp_found="$(command -v "$_jxp_self" 2>/dev/null)"
            case "$_jxp_found" in
                /*)  _jxp_dir="${_jxp_found%/*}" ;;
                */*) _jxp_dir="$(cd "$(pwd)/${_jxp_found%/*}" 2>/dev/null && pwd)" ;;
                *)   _jxp_dir="$(pwd)" ;;
            esac
            ;;
    esac

    [ -n "$_jxp_dir" ] || _jxp_dir="$(pwd)"

    # canonicalise (collapse . / .. / symlinks in the path)
    _jxp_abs="$(cd "$_jxp_dir" 2>/dev/null && pwd)"
    [ -n "$_jxp_abs" ] || _jxp_abs="$_jxp_dir"

    # if we were invoked from inside the module's bin/ directory, go up one
    case "$_jxp_abs" in
        */bin) _jxp_abs="${_jxp_abs%/bin}" ;;
    esac

    echo "$_jxp_abs"
}

if [ -n "$JXP_SELF" ]; then
    MODDIR="$(jxp_resolve_moddir "$JXP_SELF")"
else
    MODDIR="$(jxp_resolve_moddir "$0")"
fi

export MODDIR
export JXP_STATE_DIR="${JXP_STATE_DIR:-/data/local/tmp/jxp_renderer}"
export JXP_LOG_DIR="${JXP_LOG_DIR:-$JXP_STATE_DIR}"
export JXP_CONFIG="$JXP_STATE_DIR/config.json"
export JXP_DAEMON_LOG="$JXP_LOG_DIR/daemon.log"
export JXP_INJECT_LOG="$JXP_LOG_DIR/inject.log"
export JXP_SERVICE_LOG="$JXP_LOG_DIR/service.log"
export JXP_CTL="$MODDIR/bin/jxp-ctl"
export JXP_MGR="$MODDIR/bin/jxp-mgr"
export JXP_INJECT="$MODDIR/bin/jxp-inject.sh"
export JXP_SERVICE="$MODDIR/bin/jxp-service.sh"
