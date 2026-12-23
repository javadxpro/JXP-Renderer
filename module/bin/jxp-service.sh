#!/system/bin/sh
# jxp-service.sh — control the JXP-Renderer manager daemon.
#
#   jxp-service.sh start|stop|restart|status|log
# Resolve MODDIR robustly (works for absolute, relative and PATH invocation).
_jxp_env="${0%/*}/jxp-env.sh"
if [ -f "$_jxp_env" ]; then
    JXP_SELF="$0"; . "$_jxp_env"
else
    _jxp_found="$(command -v "$0" 2>/dev/null)"
    case "$_jxp_found" in
        */*) _jxp_dir="${_jxp_found%/*}" ;;
        *)   _jxp_dir="$(pwd)" ;;
    esac
    case "$_jxp_dir" in */bin) _jxp_dir="${_jxp_dir%/bin}" ;; esac
    MODDIR="$(cd "$_jxp_dir" 2>/dev/null && pwd || echo "$_jxp_dir")"
    JXP_LOG_DIR="${JXP_LOG_DIR:-/data/local/tmp/jxp_renderer}"
    JXP_DAEMON_LOG="$JXP_LOG_DIR/daemon.log"
    JXP_INJECT_LOG="$JXP_LOG_DIR/inject.log"
    JXP_SERVICE_LOG="$JXP_LOG_DIR/service.log"
    JXP_CONFIG="$JXP_LOG_DIR/config.json"
    JXP_CTL="$MODDIR/bin/jxp-ctl"
    JXP_MGR="$MODDIR/bin/jxp-mgr"
    JXP_INJECT="$MODDIR/bin/jxp-inject.sh"
    JXP_SERVICE="$MODDIR/bin/jxp-service.sh"
    export MODDIR JXP_LOG_DIR JXP_CONFIG JXP_DAEMON_LOG JXP_INJECT_LOG JXP_SERVICE_LOG
    export JXP_CTL JXP_MGR JXP_INJECT JXP_SERVICE
fi
BIN="${JXP_MGR:-$MODDIR/bin/jxp-mgr}"
LOGDIR="${JXP_LOG_DIR:-/data/local/tmp/jxp_renderer}"
LOG="${JXP_DAEMON_LOG:-$LOGDIR/daemon.log}"
PIDFILE="$LOGDIR/jxp-mgr.pid"

mkdir -p "$LOGDIR"

is_running() {
  if [ -f "$PIDFILE" ]; then
    PID=$(cat "$PIDFILE" 2>/dev/null)
    [ -n "$PID" ] && [ -d "/proc/$PID" ] && return 0
  fi
  # fall back to name match
  pidof jxp-mgr >/dev/null 2>&1
}

start() {
  if is_running; then
    echo "jxp-mgr already running (pid $(cat "$PIDFILE" 2>/dev/null || pidof jxp-mgr))"
    return 0
  fi
  [ -f "$BIN" ] || { echo "ERR missing $BIN"; return 1; }
  chmod 0755 "$BIN" 2>/dev/null
  # daemonize: nohup + redirect, record pid
  nohup "$BIN" >> "$LOG" 2>&1 &
  echo $! > "$PIDFILE"
  sleep 0.3
  if is_running; then
    echo "jxp-mgr started (pid $(cat "$PIDFILE"))"
  else
    echo "ERR jxp-mgr failed to start; see $LOG"
    return 1
  fi
}

stop() {
  if [ -f "$PIDFILE" ]; then
    kill "$(cat "$PIDFILE")" 2>/dev/null
    rm -f "$PIDFILE"
  fi
  pkill -f jxp-mgr 2>/dev/null
  echo "jxp-mgr stopped"
}

case "$1" in
  start)   start ;;
  stop)    stop ;;
  restart) stop; sleep 0.3; start ;;
  status)
    if is_running; then
      echo "running (pid $(cat "$PIDFILE" 2>/dev/null || pidof jxp-mgr))"
    else
      echo "stopped"
    fi ;;
  log)     tail -n 100 "$LOG" 2>/dev/null ;;
  *) echo "usage: jxp-service.sh start|stop|restart|status|log"; exit 1 ;;
esac
