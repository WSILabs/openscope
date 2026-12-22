#!/usr/bin/env bash
# Build OpenScope-<version>-linux-x86_64.AppImage: openscope and wsitools in
# usr/bin, libwsireader and ONNX Runtime in usr/lib, the models, notices and
# licenses in usr/share/openscope (apppaths::resourceDir), and the Qt
# libraries and plugins it loads (linuxdeploy's Qt plugin). Run after a CMake
# build on Linux.
#
#   QT_DIR=~/Qt/6.10.3/gcc_64 ./package-linux.sh [version]
#
# Downloads linuxdeploy and its Qt plugin (continuous builds) unless
# LINUXDEPLOY and LINUXDEPLOY_PLUGIN_QT point at them.
set -euo pipefail
cd "$(dirname "$0")"
BUILT="$(sed -n 's/^OPENSCOPE_VERSION:STRING=//p' build/CMakeCache.txt 2>/dev/null)"
if [ -z "$BUILT" ]; then
    echo "package-linux.sh: no build/CMakeCache.txt with OPENSCOPE_VERSION (build with CMake first)" >&2
    exit 1
fi
VERSION="${1:-$BUILT}"
if [ "$VERSION" != "$BUILT" ]; then
    echo "package-linux.sh: asked for $VERSION but the build is $BUILT (configure with -DOPENSCOPE_VERSION=$VERSION)" >&2
    exit 1
fi
QT_DIR="${QT_DIR:?set QT_DIR to the Qt install (the folder holding bin/qmake)}"
NAME="OpenScope-$VERSION-linux-x86_64"
APPDIR="build/AppDir"

TOOLS="build/linuxdeploy"
mkdir -p "$TOOLS"
LD="${LINUXDEPLOY:-$TOOLS/linuxdeploy-x86_64.AppImage}"
LDQT="${LINUXDEPLOY_PLUGIN_QT:-$TOOLS/linuxdeploy-plugin-qt-x86_64.AppImage}"
[ -x "$LD" ] || { curl -fsSL -o "$LD" https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage; chmod +x "$LD"; }
[ -x "$LDQT" ] || { curl -fsSL -o "$LDQT" https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-x86_64.AppImage; chmod +x "$LDQT"; }
export PATH="$(cd "$(dirname "$LDQT")" && pwd):$PATH"  # linuxdeploy finds its plugins on PATH
export APPIMAGE_EXTRACT_AND_RUN=1                          # no FUSE needed

for f in build/openscope build/wsitools build/libwsireader.so build/libonnxruntime.so.1 \
         build/THIRD-PARTY-NOTICES.txt build/models/mobilesam_encoder.onnx build/models/mobilesam_decoder.onnx; do
    [ -e "$f" ] || { echo "package-linux.sh: no $f" >&2; exit 1; }
done
[ -d build/LICENSES ] || { echo "package-linux.sh: no build/LICENSES" >&2; exit 1; }

rm -rf "$APPDIR" "build/$NAME.AppImage"
mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/lib" "$APPDIR/usr/share/openscope/models"
cp build/openscope build/wsitools "$APPDIR/usr/bin/"
cp build/libwsireader.so build/libonnxruntime.so.1 "$APPDIR/usr/lib/"
cp build/models/mobilesam_encoder.onnx build/models/mobilesam_decoder.onnx "$APPDIR/usr/share/openscope/models/"
cp -r build/LICENSES build/THIRD-PARTY-NOTICES.txt "$APPDIR/usr/share/openscope/"

export QMAKE="$QT_DIR/bin/qmake"
export LD_LIBRARY_PATH="$PWD/$APPDIR/usr/lib:$QT_DIR/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export EXTRA_QT_MODULES="svg"
# Wayland too, when this Qt has the plugin (else X11, which Wayland desktops
# run through XWayland).
if [ -f "$QT_DIR/plugins/platforms/libqwayland.so" ]; then
    export EXTRA_PLATFORM_PLUGINS="libqwayland.so"
elif [ -f "$QT_DIR/plugins/platforms/libqwayland-generic.so" ]; then
    export EXTRA_PLATFORM_PLUGINS="libqwayland-generic.so"
fi
export LINUXDEPLOY_OUTPUT_VERSION="$VERSION"
export OUTPUT="build/$NAME.AppImage"
"$LD" --appdir "$APPDIR" \
    --executable "$APPDIR/usr/bin/openscope" \
    --library "$APPDIR/usr/lib/libwsireader.so" --library "$APPDIR/usr/lib/libonnxruntime.so.1" \
    --desktop-file resources/linux/openscope.desktop \
    --icon-file resources/openscope.png \
    --plugin qt --output appimage
echo "files:"; (cd "$APPDIR" && find . -type f | sort | sed -n '1,400p')
sha256sum "build/$NAME.AppImage"
