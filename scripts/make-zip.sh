# Flashable Magisk module packaging.
# Kept separate so CI can re-package an already-built module directory.
#!/usr/bin/env bash
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
MODULE="$ROOT/module"
DIST="$ROOT/dist"

VERSION=$(grep -E '^version=' "$MODULE/module.prop" | head -1 | cut -d= -f2)
[ -n "$VERSION" ] || VERSION="v0.0.0"

rm -rf "$DIST"
mkdir -p "$DIST"
ZIP="$DIST/JXP-Renderer-$VERSION.zip"

find "$MODULE" -name '*.sh' -exec chmod 0755 {} + 2>/dev/null || true
[ -f "$MODULE/bin/jxp" ] && chmod 0755 "$MODULE/bin/jxp"
[ -f "$MODULE/bin/jxp-mgr" ] && chmod 0755 "$MODULE/bin/jxp-mgr"
[ -f "$MODULE/bin/jxp-ctl" ] && chmod 0755 "$MODULE/bin/jxp-ctl"

( cd "$MODULE" && zip -qr9 "$ZIP" . -x '.DS_Store' -x '*.bak' )

echo "$ZIP"
