#!/system/bin/sh
# JXP-Renderer — Magisk installer script.
#
# Runs inside Magisk's module installation environment. Sets permissions and
# prepares the state directory. Nothing outside the module directory is
# modified here: the per-app injection happens later, at runtime, through the
# manager daemon (see service.sh / bin/jxp-inject.sh).

SKIPUNZIP=0

ui_print "*******************************"
ui_print "  JXP-Renderer"
ui_print "  frame pacing / res scale / sharpen"
ui_print "*******************************"

# ---- ABI selection -------------------------------------------------------
# The shim is injected into 64-bit app processes on arm64 devices and into
# 32-bit processes on legacy devices. Both binaries ship in the zip.
ARCH="$(getprop ro.product.cpu.abi 2>/dev/null)"
ui_print "- device ABI: $ARCH"

case "$ARCH" in
  arm64*)
    ui_print "- arm64-v8a shim will be used"
    ;;
  armeabi*)
    ui_print "- armeabi-v7a shim will be used"
    ;;
  *)
    ui_print "! unknown ABI '$ARCH' — keeping both shims"
    ;;
esac

# ---- permissions ---------------------------------------------------------
ui_print "- setting permissions"
set_perm_recursive "$MODPATH" 0 0 0755 0644
set_perm_recursive "$MODPATH/bin" 0 0 0755 0755
set_perm "$MODPATH/service.sh"          0 0 0755
set_perm "$MODPATH/post-fs-data.sh"     0 0 0755
set_perm "$MODPATH/uninstall.sh"        0 0 0755
set_perm "$MODPATH/bin/jxp"             0 0 0755
set_perm "$MODPATH/bin/jxp-mgr"         0 0 0755
set_perm "$MODPATH/bin/jxp-ctl"         0 0 0755
set_perm "$MODPATH/bin/jxp-inject.sh"   0 0 0755
set_perm "$MODPATH/bin/jxp-service.sh"  0 0 0755
set_perm "$MODPATH/bin/jxp-watch.sh"   0 0 0755
set_perm "$MODPATH/system/bin/jxp" 0 0 0755

# ---- state directory -----------------------------------------------------
STATE=/data/local/tmp/jxp_renderer
ui_print "- preparing $STATE"
mkdir -p "$STATE"
chmod 0755 "$STATE"
if [ ! -f "$STATE/config.json" ] && [ -f "$MODPATH/jxp/config.json" ]; then
  cp "$MODPATH/jxp/config.json" "$STATE/config.json"
  chmod 0644 "$STATE/config.json"
  ui_print "- default config installed"
fi

# ---- CLI on PATH ---------------------------------------------------------
# `su -c 'jxp help'` should work from any shell, so expose the CLI through
# /system/bin (Magisk overlays this; it never touches the real partition).
ui_print "- installing CLI shortcut"
mkdir -p "$MODPATH/system/bin"
cat > "$MODPATH/system/bin/jxp" <<'EOF'
#!/system/bin/sh
# JXP-Renderer CLI entry point (Magisk systemless /system/bin overlay).
exec sh /data/adb/modules/jxp_renderer/bin/jxp "$@"
EOF
chmod 0755 "$MODPATH/system/bin/jxp"

ui_print "- WebUI available in Magisk after reboot"
ui_print "- CLI: su -c 'jxp help'"
ui_print " "
ui_print "  NOTE: nothing is modified globally. The renderer is injected"
ui_print "  per app, and only for apps you explicitly enable."
ui_print "*******************************"
