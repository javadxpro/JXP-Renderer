#!/system/bin/sh
# JXP-Renderer — post-fs-data (early boot).
# Only prepares the state dir and permissions; no system files are touched.
MODDIR=${0%/*}

STATE=/data/local/tmp/jxp_renderer
mkdir -p "$STATE"
chmod 0755 "$STATE"

# Copy the bundled default config on first install (daemon owns it afterwards).
if [ ! -f "$STATE/config.json" ] && [ -f "$MODDIR/jxp/config.json" ]; then
  cp "$MODDIR/jxp/config.json" "$STATE/config.json"
  chmod 0644 "$STATE/config.json"
fi
