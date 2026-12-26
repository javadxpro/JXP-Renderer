#!/system/bin/sh
# JXP-Renderer — uninstall.
#
# Removes the injected shim from every configured target app and stops the
# daemon. System libraries were never touched, so nothing else is required.
MODDIR=${0%/*}
STATE=/data/local/tmp/jxp_renderer
CTL="$MODDIR/bin/jxp-ctl"
INJ="$MODDIR/bin/jxp-inject.sh"

LOG=$STATE/uninstall.log
mkdir -p "$STATE"
echo "uninstall $(date)" >> "$LOG"

# stop the daemon
[ -x "$MODDIR/bin/jxp-service.sh" ] && sh "$MODDIR/bin/jxp-service.sh" stop >> "$LOG" 2>&1

# stop the update watcher
if [ -f "$STATE/jxp-watch.pid" ]; then
  kill "$(cat "$STATE/jxp-watch.pid")" 2>/dev/null
  rm -f "$STATE/jxp-watch.pid"
fi
pkill -f jxp-watch.sh 2>/dev/null

# remove the shim from every target listed in the config
if [ -f "$STATE/config.json" ]; then
  PKGS=$(sed -n 's/.*"targets":{\(.*\)}.*/\1/p' "$STATE/config.json" \
         | grep -o '"[A-Za-z0-9._]*":' | tr -d '":' )
  # more robust: pull every key under "targets"
  PKGS=$(tr ',' '\n' < "$STATE/config.json" | grep -o '"[A-Za-z][A-Za-z0-9_.]*\.[A-Za-z0-9_.]*":{' | sed 's/[":{]//g')
  for P in $PKGS; do
    [ -n "$P" ] || continue
    [ -x "$INJ" ] && sh "$INJ" "$P" remove >> "$LOG" 2>&1
    echo "removed shim from $P" >> "$LOG"
  done
fi

# the injected copies themselves live inside each app's data dir; Android
# restores them on app reinstall/update, so nothing else is needed.
echo "done" >> "$LOG"
exit 0
