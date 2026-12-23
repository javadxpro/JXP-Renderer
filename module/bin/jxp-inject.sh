#!/system/bin/sh
# jxp-inject.sh — inject the JXP shim into ONE app's local native lib dir.
#
#   jxp-inject.sh <package> [remove]
#
# Why this method (GLTools style):
#   * the shim is copied next to the app's own libraries, under the names the
#     app dlopen()s first: libEGL.so / libvulkan.so
#   * Android puts the app's nativeLibraryDir ahead of /system/lib64 in the
#     dynamic linker search path, so the app loads OUR libEGL.so
#   * the shim forwards every symbol to the real driver by absolute path, so
#     the graphics stack keeps working if the shim is broken -> the crash is
#     contained to this single app, never to system_server / SurfaceFlinger.
#   * no global replacement of /system/lib64/libEGL.so => no bootloop risk.
#
# Requires root. Run at boot (service.sh) and whenever a target is enabled.

PKG="$1"
MODE="$2"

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

SHIM64="$MODDIR/system/lib64/libjxp_renderer.so"
SHIM32="$MODDIR/system/lib/libjxp_renderer.so"
LOG="${JXP_INJECT_LOG:-/data/local/tmp/jxp_renderer/inject.log}"
mkdir -p "${JXP_LOG_DIR:-/data/local/tmp/jxp_renderer}"

log() { echo "$(date '+%H:%M:%S') $*" >> "$LOG"; }
say() { echo "$*"; log "$*"; }

if [ -z "$PKG" ]; then
  echo "usage: jxp-inject.sh <package> [remove]"
  exit 1
fi

# --- locate the app's native library directory -----------------------------
# Preferred source of truth: the package manager itself.
#   dumpsys package <pkg> | grep legacyNativeLibraryDir / nativeLibraryRoot
# Fallback: derive it from the APK path (works on every Android version).
NATIVE_DIR=""
NATIVE_DIR=$(dumpsys package "$PKG" 2>/dev/null \
             | sed -n 's/.*legacyNativeLibraryDir=//p' | head -n1)
if [ -n "$NATIVE_DIR" ] && [ -d "$NATIVE_DIR" ]; then
  # Android 8+ uses a "lib" symlink inside that dir pointing at the real dir
  if [ -d "$NATIVE_DIR/lib" ]; then NATIVE_DIR="$NATIVE_DIR/lib"; fi
  if [ -d "$NATIVE_DIR/arm64" ]; then NATIVE_DIR="$NATIVE_DIR/arm64"; fi
else
  APK=$(pm path "$PKG" 2>/dev/null | head -n1 | sed 's/^package://')
  if [ -z "$APK" ]; then
    say "ERR package not installed: $PKG"
    exit 1
  fi
  APPDIR=$(dirname "$APK")                    # /data/app/~~xxx==/pkg-yyy==
  PRIMARY=$(getprop ro.product.cpu.abi)
  case "$PRIMARY" in
    arm64*) WANT="arm64" ;;
    *)      WANT="arm" ;;
  esac
  if   [ -d "$APPDIR/lib/$WANT" ]; then NATIVE_DIR="$APPDIR/lib/$WANT"
  elif [ -d "$APPDIR/lib/arm64" ]; then NATIVE_DIR="$APPDIR/lib/arm64"
  elif [ -d "$APPDIR/lib" ]; then NATIVE_DIR="$APPDIR/lib"
  fi
fi

if [ -z "$NATIVE_DIR" ] || [ ! -d "$NATIVE_DIR" ]; then
  # Last resort: the app ships no .so of its own (a Unity/UE game always
  # does, but plain Java apps do not). Create the dir so the linker picks it
  # up — on Android 8+ the linker only searches nativeLibraryDir, which for
  # such apps is a symlink to the (possibly empty) lib dir.
  APK=$(pm path "$PKG" 2>/dev/null | head -n1 | sed 's/^package://')
  if [ -z "$APK" ]; then
    say "ERR package not installed: $PKG"
    exit 1
  fi
  APPDIR=$(dirname "$APK")
  NATIVE_DIR="$APPDIR/lib/arm64"
  PRIMARY=$(getprop ro.product.cpu.abi)
  case "$PRIMARY" in arm64*) : ;; *) NATIVE_DIR="$APPDIR/lib/arm" ;; esac
  mkdir -p "$NATIVE_DIR" 2>/dev/null
  if [ ! -d "$NATIVE_DIR" ]; then
    say "ERR no native lib dir for $PKG (app has no .so and dir not creatable)"
    exit 1
  fi
  log "created native dir for $PKG: $NATIVE_DIR"
fi

D="$NATIVE_DIR"
log "target $PKG -> $D"

# --- remove mode -----------------------------------------------------------
if [ "$MODE" = "remove" ]; then
  rm -f "$D/libEGL.so" "$D/libvulkan.so" 2>/dev/null
  # restore originals if we backed them up
  if [ -d "$D/.jxp_backup" ]; then
    for NAME in libEGL.so libvulkan.so; do
      [ -f "$D/.jxp_backup/$NAME" ] && cp -f "$D/.jxp_backup/$NAME" "$D/$NAME" 2>/dev/null
    done
  fi
  say "OK removed from $D"
  exit 0
fi

# --- install mode ----------------------------------------------------------
PRIMARY=$(getprop ro.product.cpu.abi)
IS64=1
case "$PRIMARY" in armeabi*|x86) IS64=0 ;; esac
if [ $IS64 -eq 1 ]; then SRC="$SHIM64"; else SRC="$SHIM32"; fi
if [ ! -f "$SRC" ]; then
  say "ERR shim binary missing: $SRC"
  exit 1
fi

# /data is normally rw already; remount only as a safety net (ignore failure:
# modern Android uses ext4 overlayfs where this is not needed).
mount -o rw,remount /data 2>/dev/null

BACKUP="$D/.jxp_backup"
mkdir -p "$BACKUP"

# back the original libraries up exactly once, and never back up our own shim
for NAME in libEGL.so libvulkan.so; do
  if [ -f "$D/$NAME" ] && [ ! -f "$BACKUP/$NAME" ]; then
    if ! cmp -s "$D/$NAME" "$SRC"; then
      cp -f "$D/$NAME" "$BACKUP/$NAME" 2>/dev/null
      log "backed up original $NAME"
    fi
  fi
done

if ! cp -f "$SRC" "$D/libEGL.so"; then
  say "ERR copy libEGL.so failed (is $D writable?)"
  exit 1
fi
cp -f "$SRC" "$D/libvulkan.so" 2>/dev/null   # Vulkan apps only; harmless otherwise

# Restore ownership and SELinux context so the app can still map the library.
# `stat -c` exists in toybox (Android 6+); fall back to ls parsing otherwise.
OWNER=$(stat -c '%u:%g' "$D" 2>/dev/null)
if [ -z "$OWNER" ]; then
  OWNER=$(ls -ldn "$D" 2>/dev/null | awk '{print $3":"$4}')
fi
if [ -n "$OWNER" ]; then
  chown "$OWNER" "$D/libEGL.so" "$D/libvulkan.so" 2>/dev/null
fi

CTX=$(ls -Zd "$D" 2>/dev/null | awk '{print $1}')
if [ -n "$CTX" ]; then
  chcon "$CTX" "$D/libEGL.so" "$D/libvulkan.so" 2>/dev/null
else
  chcon u:object_r:apk_data_file:s0 "$D/libEGL.so" "$D/libvulkan.so" 2>/dev/null
fi
chmod 0644 "$D/libEGL.so" "$D/libvulkan.so" 2>/dev/null

# force-stop the app so the next start picks the shim up at process launch
am force-stop "$PKG" >/dev/null 2>&1

say "OK injected into $D"
exit 0
