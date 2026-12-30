#!/usr/bin/env bash
# Build NSU-NetLogin-v<version>-macos-universal.dmg from the built .app bundle.
# Usage: build-dmg.sh <path-to-NSU-NetLogin.app> <version> <output-dmg>
set -euo pipefail

APP="${1:?path to NSU-NetLogin.app}"
VERSION="${2:-2.1.0}"
OUT_FILE="${3:-NSU-NetLogin-v${VERSION}-macos-universal.dmg}"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SRC_ICON="$ROOT/packaging/assets/logo.png"

if [ ! -d "$APP" ]; then
    echo "App bundle not found: $APP" >&2
    exit 1
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
ICONSET="$WORK/NSU-NetLogin.iconset"
mkdir -p "$ICONSET"
for s in 16 32 64 128 256 512; do
    sips -z "$s" "$s" "$SRC_ICON" --out "$ICONSET/icon_${s}x${s}.png" >/dev/null
    d=$((s * 2))
    sips -z "$d" "$d" "$SRC_ICON" --out "$ICONSET/icon_${s}x${s}@2x.png" >/dev/null
done
ICNS="$WORK/NSU-NetLogin.icns"
iconutil -c icns "$ICONSET" -o "$ICNS"
mkdir -p "$APP/Contents/Resources"
cp "$ICNS" "$APP/Contents/Resources/NSU-NetLogin.icns"

# Ad-hoc sign so Apple Silicon accepts the bundle; CI has no Developer ID.
codesign --force --deep --sign - "$APP" >/dev/null 2>&1 || true

STAGE="$WORK/stage"
mkdir -p "$STAGE"
cp -R "$APP" "$STAGE/"
ln -s /Applications "$STAGE/Applications"
mkdir -p "$(dirname "$OUT_FILE")"
hdiutil create -volname "NSU-NetLogin" -srcfolder "$STAGE" -ov -format UDZO "$OUT_FILE"
echo "Built $OUT_FILE"