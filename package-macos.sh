#!/usr/bin/env bash
# Build OpenScope-<version>-macos-arm64.dmg from build/OpenScope.app: the Qt
# frameworks and plugins it loads (macdeployqt), libwsireader and ONNX Runtime
# in Contents/Frameworks, wsitools in Contents/MacOS, the models, notices and
# licenses in Contents/Resources (CMake puts those in the bundle). Run after
# a CMake build on macOS.
#
#   QT_DIR=~/Qt/6.10.3/macos ./package-macos.sh [version]
#
# Signing: ad hoc by default (no Apple account; Gatekeeper asks on first
# open). Set SIGN_IDENTITY to a "Developer ID Application: ..." identity to
# sign for distribution; notarizing is a separate step after this (notarytool).
set -euo pipefail
cd "$(dirname "$0")"
BUILT="$(sed -n 's/^OPENSCOPE_VERSION:STRING=//p' build/CMakeCache.txt 2>/dev/null)"
if [ -z "$BUILT" ]; then
    echo "package-macos.sh: no build/CMakeCache.txt with OPENSCOPE_VERSION (build with CMake first)" >&2
    exit 1
fi
VERSION="${1:-$BUILT}"
if [ "$VERSION" != "$BUILT" ]; then
    echo "package-macos.sh: asked for $VERSION but the build is $BUILT (configure with -DOPENSCOPE_VERSION=$VERSION)" >&2
    exit 1
fi
QT_DIR="${QT_DIR:?set QT_DIR to the Qt install (the folder holding bin/macdeployqt)}"
IDENTITY="${SIGN_IDENTITY:--}"
NAME="OpenScope-$VERSION-macos-arm64"
STAGE="build/$NAME"
APP="$STAGE/OpenScope.app"

[ -d build/OpenScope.app ] || { echo "package-macos.sh: no build/OpenScope.app" >&2; exit 1; }
for f in Contents/MacOS/wsitools Contents/Resources/THIRD-PARTY-NOTICES.txt Contents/Resources/LICENSES \
         Contents/Resources/models/mobilesam_encoder.onnx Contents/Resources/models/mobilesam_decoder.onnx \
         Contents/Frameworks/libwsireader.dylib Contents/Frameworks/libonnxruntime.1.dylib; do
    [ -e "build/OpenScope.app/$f" ] || { echo "package-macos.sh: the bundle has no $f" >&2; exit 1; }
done

rm -rf "$STAGE" "build/$NAME.dmg"
mkdir -p "$STAGE"
cp -R build/OpenScope.app "$APP"
"$QT_DIR/bin/macdeployqt" "$APP" -always-overwrite
# Plugins we never load (network, TLS); of the image plugins, Snapshot
# writes JPEG and the toolbar icons are SVG.
P="$APP/Contents/PlugIns"
rm -rf "$P"/{networkinformation,tls,generic} "$APP"/Contents/Frameworks/QtNetwork.framework
find "$P/imageformats" -type f ! -name 'libqjpeg.dylib' ! -name 'libqsvg.dylib' -delete 2>/dev/null || true

# Sign inside out: libraries and helpers, then the app.
OPTS=(--force --timestamp=none --sign "$IDENTITY")
[ "$IDENTITY" != "-" ] && OPTS=(--force --timestamp --options runtime --sign "$IDENTITY")
find "$APP/Contents/Frameworks" "$APP/Contents/PlugIns" -type f \( -name '*.dylib' -o -perm -u+x \) -print0 |
    while IFS= read -r -d '' f; do
        if file "$f" | grep -q Mach-O; then codesign "${OPTS[@]}" "$f"; fi
    done
find "$APP/Contents/Frameworks" -maxdepth 1 -name '*.framework' -print0 |
    while IFS= read -r -d '' f; do codesign "${OPTS[@]}" "$f"; done
codesign "${OPTS[@]}" "$APP/Contents/MacOS/wsitools"
codesign "${OPTS[@]}" "$APP"
codesign --verify --deep --strict "$APP"

# A disk image with the app and a link to Applications.
ln -s /Applications "$STAGE/Applications"
cp build/THIRD-PARTY-NOTICES.txt "$STAGE/"
hdiutil create -volname "OpenScope $VERSION" -srcfolder "$STAGE" -ov -format UDZO "build/$NAME.dmg" >/dev/null
echo "files:"; (cd "$APP" && find . -type f | sort | sed -n '1,400p')
shasum -a 256 "build/$NAME.dmg"
