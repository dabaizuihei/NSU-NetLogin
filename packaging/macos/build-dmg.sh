#!/usr/bin/env bash
# Build NSU-NetLogin-v<version>-macos-universal.dmg from the built .app bundle.
# Usage: build-dmg.sh <path-to-NSU-NetLogin.app> <version> <output-dmg>
set -euo pipefail

APP="${1:?path to NSU-NetLogin.app}"
VERSION="${2:-2.1.3}"
OUT_FILE="${3:-NSU-NetLogin-v${VERSION}-macos-universal.dmg}"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SRC_ICON="$ROOT/packaging/assets/logo.png"

if [ ! -d "$APP" ]; then
    echo "App bundle not found: $APP" >&2
    exit 1
fi

WORK="$(mktemp -d)"
MNT="/Volumes/NSU-NetLogin"
RW_DMG="$WORK/rw.dmg"
ATTACHED_DEV=""

cleanup() {
    if [ -n "$ATTACHED_DEV" ]; then
        hdiutil detach "$ATTACHED_DEV" -quiet 2>/dev/null || hdiutil detach "$ATTACHED_DEV" -force 2>/dev/null || true
    fi
    rm -rf "$WORK"
}
trap cleanup EXIT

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

# Clean, dependency-free PNG background (640x392) with subtle gradient and drag arrow.
BG_PNG="$WORK/dmg-background.png"
python3 - "$BG_PNG" <<'PYBG'
import struct, sys, zlib

W, H = 640, 392
rows = []
for y in range(H):
    row = bytearray([0])
    t = y / max(1, H - 1)
    br, bg_, bb = int(248 - 8 * t), int(250 - 6 * t), int(255 - 3 * t)
    for x in range(W):
        cr, cg, cb = br, bg_, bb
        # Clean blue drag arrow centered between icons at (170,180) and (470,180)
        in_shaft = (246 <= x <= 370 and 180 <= y <= 192)
        in_head = False
        if 370 < x <= 398:
            half = (398 - x) * 0.75 + 6.0
            in_head = abs(y - 186.0) <= half
        if in_shaft or in_head:
            cr, cg, cb = 59, 130, 246
        row.extend((cr, cg, cb, 255))
    rows.append(bytes(row))

raw = b''.join(rows)
def chunk(tag, data):
    return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data) & 0xffffffff)

png = b'\x89PNG\r\n\x1a\n'
png += chunk(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 6, 0, 0, 0))
png += chunk(b'IDAT', zlib.compress(raw, 9))
png += chunk(b'IEND', b'')
open(sys.argv[1], 'wb').write(png)
PYBG

hdiutil create -volname "NSU-NetLogin" -size 128m -fs HFS+ -ov "$RW_DMG" >/dev/null
ATTACH_OUT="$(hdiutil attach -readwrite -noverify -noautoopen "$RW_DMG")"
ATTACHED_DEV="$(printf '%s\n' "$ATTACH_OUT" | grep -Eo '/dev/disk[0-9]+' | head -n 1)"
if [ -z "$ATTACHED_DEV" ] || [ ! -d "$MNT" ]; then
    echo "Failed to attach DMG" >&2
    exit 1
fi

cp -R "$APP" "$MNT/"
ln -s /Applications "$MNT/Applications"
mkdir -p "$MNT/.background"
cp "$BG_PNG" "$MNT/.background/dmg-background.png"
cp "$ICNS" "$MNT/.VolumeIcon.icns"
chflags hidden "$MNT/.background" "$MNT/.VolumeIcon.icns" 2>/dev/null || true

# Apply Finder layout and persist .DS_Store (classic tell-disk form, verified on macOS).
for _attempt in 1 2 3; do
    if osascript <<'OSA'
tell application "Finder"
    tell disk "NSU-NetLogin"
        open
        set current view of container window to icon view
        set toolbar visible of container window to false
        set statusbar visible of container window to false
        set bounds of container window to {120, 120, 760, 512}
        set viewOptions to icon view options of container window
        set arrangement of viewOptions to not arranged
        set icon size of viewOptions to 96
        set shows item info of viewOptions to false
        set background picture of viewOptions to file ".background:dmg-background.png"
        set position of item "NSU-NetLogin.app" to {170, 180}
        set position of item "Applications" to {470, 180}
        close
        delay 1
        open
        update without registering applications
        delay 1
        close
        delay 1
    end tell
end tell
OSA
    then
        break
    fi
    sleep 1
done

sync
# Detach with retries and force fallback: Finder / QuickLook can briefly hold the volume busy
# right after osascript layout (hdiutil exit code 16 = EBUSY).
detached=0
for _attempt in 1 2 3 4 5; do
    if hdiutil detach "$ATTACHED_DEV" -quiet; then
        detached=1
        break
    fi
    sleep 2
done
if [ "$detached" -ne 1 ]; then
    hdiutil detach "$ATTACHED_DEV" -force -quiet
fi
ATTACHED_DEV=""

mkdir -p "$(dirname "$OUT_FILE")"
hdiutil convert "$RW_DMG" -format UDZO -imagekey zlib-level=9 -ov -o "$OUT_FILE" >/dev/null
hdiutil verify "$OUT_FILE" >/dev/null
echo "Built $OUT_FILE"
