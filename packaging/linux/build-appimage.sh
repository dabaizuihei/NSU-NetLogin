#!/usr/bin/env bash
# Build NSU-NetLogin-v<version>-linux-x86_64.AppImage from a Linux build directory.
# Usage: build-appimage.sh <build-dir> <version> <output-AppImage>
set -euo pipefail

BUILD_DIR="${1:?build directory}"
VERSION="${2:-2.1.1}"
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
mkdir -p "$APPDIR/usr/lib"

# Bundle ayatana/libappindicator and dbusmenu runtime libs so tray icon works even on
# distros that do not preinstall them. Do not bundle GTK/glib themselves (use host GTK3).
LDCONFIG_BIN="$(command -v ldconfig 2>/dev/null || echo /sbin/ldconfig)"
if [ -x "$LDCONFIG_BIN" ]; then
    for soname in libayatana-appindicator3.so.1 libappindicator3.so.1 libdbusmenu-glib.so.4 libdbusmenu-gtk3.so.4; do
        so_path="$("$LDCONFIG_BIN" -p 2>/dev/null | awk -v s="$soname" '$1 == s {print $NF; exit}')"
        if [ -n "$so_path" ] && [ -f "$so_path" ]; then
            cp -L "$so_path" "$APPDIR/usr/lib/$soname"
            chmod 0755 "$APPDIR/usr/lib/$soname"
        fi
    done
fi

install -m 0755 "$BUILD_DIR/NSU-NetLogin" "$APPDIR/usr/bin/NSU-NetLogin"
install -m 0755 "$BUILD_DIR/nsu" "$APPDIR/usr/bin/nsu"
install -m 0644 "$ROOT/packaging/assets/logo.png" "$APPDIR/usr/share/icons/hicolor/256x256/apps/nsu-netlogin.png"
install -m 0644 "$ROOT/packaging/linux/nsu-netlogin.desktop" "$APPDIR/usr/share/applications/nsu-netlogin.desktop"
cp "$APPDIR/usr/share/applications/nsu-netlogin.desktop" "$APPDIR/nsu-netlogin.desktop"
# Regular icon file (not a symlink) at AppDir root plus .DirIcon for AppImage launchers/docks.
install -m 0644 "$ROOT/packaging/assets/logo.png" "$APPDIR/nsu-netlogin.png"
ln -sf nsu-netlogin.png "$APPDIR/.DirIcon"

cat > "$APPDIR/AppRun" <<'EOF'
#!/bin/sh
HERE="$(dirname "$(readlink -f "$0")")"
if [ "${1:-}" = "cli" ]; then
    shift
    exec "$HERE/usr/bin/nsu" "$@"
fi
export LD_LIBRARY_PATH="$HERE/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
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