#!/usr/bin/env bash
# Build NSU-NetLogin-v<version>-linux-x86_64.AppImage from a Linux build directory.
# Usage: build-appimage.sh <build-dir> <version> <output-AppImage>
set -euo pipefail

BUILD_DIR="${1:?build directory}"
VERSION="${2:-2.0.0}"
OUT_FILE="${3:-NSU-NetLogin-v${VERSION}-linux-x86_64.AppImage}"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"

if [ ! -x "$BUILD_DIR/NSU-NetLogin" ] || [ ! -x "$BUILD_DIR/nsu" ]; then
    echo "Missing GUI or CLI binary in $BUILD_DIR" >&2
    exit 1
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
APPDIR="$WORK/NSU-NetLogin.AppDir"
mkdir -p "$APPDIR/usr/bin" \
         "$APPDIR/usr/share/applications" \
         "$APPDIR/usr/share/icons/hicolor/256x256/apps"

install -m 0755 "$BUILD_DIR/NSU-NetLogin" "$APPDIR/usr/bin/NSU-NetLogin"
install -m 0755 "$BUILD_DIR/nsu" "$APPDIR/usr/bin/nsu"
install -m 0644 "$ROOT/packaging/assets/logo.png" "$APPDIR/usr/share/icons/hicolor/256x256/apps/nsu-netlogin.png"
install -m 0644 "$ROOT/packaging/linux/nsu-netlogin.desktop" "$APPDIR/usr/share/applications/nsu-netlogin.desktop"
cp "$APPDIR/usr/share/applications/nsu-netlogin.desktop" "$APPDIR/nsu-netlogin.desktop"
ln -sf usr/share/icons/hicolor/256x256/apps/nsu-netlogin.png "$APPDIR/nsu-netlogin.png"

cat > "$APPDIR/AppRun" <<'EOF'
#!/bin/sh
HERE="$(dirname "$(readlink -f "$0")")"
if [ "${1:-}" = "cli" ]; then
    shift
    exec "$HERE/usr/bin/nsu" "$@"
fi
exec "$HERE/usr/bin/NSU-NetLogin" "$@"
EOF
chmod 0755 "$APPDIR/AppRun"

MACHINE="$(uname -m)"
case "$MACHINE" in
    x86_64) APPIMAGETOOL_ARCH="x86_64" ;;
    aarch64|arm64) APPIMAGETOOL_ARCH="aarch64" ;;
    *) echo "Unsupported machine architecture: $MACHINE" >&2; exit 1 ;;
esac

TOOL="${APPIMAGETOOL:-/tmp/appimagetool-${APPIMAGETOOL_ARCH}.AppImage}"
if [ ! -x "$TOOL" ]; then
    curl -fsSL --retry 3 -o "$TOOL" \
        "https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-${APPIMAGETOOL_ARCH}.AppImage"
    chmod +x "$TOOL"
fi

mkdir -p "$(dirname "$OUT_FILE")"
ARCH="$APPIMAGETOOL_ARCH" APPIMAGE_EXTRACT_AND_RUN=1 "$TOOL" --no-appstream "$APPDIR" "$OUT_FILE"
chmod 0755 "$OUT_FILE"
echo "Built $OUT_FILE"