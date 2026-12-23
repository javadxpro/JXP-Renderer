#!/system/bin/sh
# JXP-Renderer — late_start service.
#
# Starts the native manager daemon (jxp-mgr) as root and re-applies per-app
# injection for every enabled target after boot.
MODDIR=${0%/*}
LOGDIR=/data/local/tmp/jxp_renderer
LOG=$LOGDIR/service.log
export JXP_STATE_DIR="$LOGDIR"
export JXP_LOG_DIR="$LOGDIR"

mkdir -p "$LOGDIR"

log() { echo "$(date '+%Y-%m-%d %H:%M:%S') $*" >> "$LOG"; }

log "service.sh start (MODDIR=$MODDIR)"

# make sure the binaries are executable
chmod 0755 "$MODDIR/bin/jxp-mgr" "$MODDIR/bin/jxp-ctl" "$MODDIR/bin/jxp-inject.sh" \
           "$MODDIR/bin/jxp-service.sh" "$MODDIR/bin/jxp" "$MODDIR/bin/jxp-watch.sh" 2>/dev/null

# give the system a moment to finish booting (pm/package manager must be ready)
i=0
while [ $i -lt 60 ]; do
  [ "$(getprop sys.boot_completed)" = "1" ] && break
  sleep 1
  i=$((i+1))
done

# default config on first boot (daemon also creates one if missing)
if [ ! -f "$LOGDIR/config.json" ] && [ -f "$MODDIR/jxp/config.json" ]; then
  cp "$MODDIR/jxp/config.json" "$LOGDIR/config.json"
  chmod 0644 "$LOGDIR/config.json"
fi

# start the daemon (idempotent) — absolute path, so \$0 resolution is exact
sh "$MODDIR/bin/jxp-service.sh" start >> "$LOG" 2>&1

# inject all enabled targets
"$MODDIR/bin/jxp-ctl" INJECT_ALL >> "$LOG" 2>&1

# keep the injection alive across app updates (they wipe nativeLibraryDir)
if ! pidof jxp-watch.sh >/dev/null 2>&1; then
  nohup sh "$MODDIR/bin/jxp-watch.sh" >> "$LOG" 2>&1 &
  echo $! > "$LOGDIR/jxp-watch.pid"
  log "watcher started (pid $(cat "$LOGDIR/jxp-watch.pid"))"
fi

log "service.sh done"
