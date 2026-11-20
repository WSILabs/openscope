#!/usr/bin/env bash
# Build a portable folder + zip: openscope-qt.exe, libopentile.dll, the Qt
# DLLs/plugins it actually loads (signed by The Qt Company) and the MSVC
# runtime (signed by Microsoft). Run after build.cmd.
#
#   QT_DIR=.../Qt/6.10.3/msvc2022_64 ./package.sh [version]
set -euo pipefail
cd "$(dirname "$0")"
VERSION="${1:-0.0.1}"
QT_DIR="${QT_DIR:-$HOME/tools/Qt/6.10.3/msvc2022_64}"
VS="${VS:-/c/Program Files/Microsoft Visual Studio/2022/Community}"
OUT="build/OpenScope-qt-$VERSION"

rm -rf "$OUT" "$OUT.zip"
mkdir -p "$OUT"
cp build/openscope-qt.exe build/libopentile.dll "$OUT/"
"$QT_DIR/bin/windeployqt" --release --no-translations --no-system-d3d-compiler \
    --no-opengl-sw --no-compiler-runtime "$OUT/openscope-qt.exe" >/dev/null
# windeployqt adds network/TLS/icon-engine/image plugins we never load, and a
# copy of Windows' own icuuc.dll (present since Windows 10 1903). Qt6Svg.dll
# stays: the toolbar icons are SVGs rendered by our own icon engine.
rm -rf "$OUT"/{Qt6Network.dll,icuuc.dll,generic,iconengines,imageformats,networkinformation,tls}
CRT="$(ls -d "$VS"/VC/Redist/MSVC/*/x64/Microsoft.VC143.CRT | tail -1)"
cp "$CRT"/{msvcp140.dll,msvcp140_1.dll,msvcp140_2.dll,vcruntime140.dll,vcruntime140_1.dll} "$OUT/"

(cd build && powershell -NoProfile -Command "Compress-Archive -Path 'OpenScope-qt-$VERSION' -DestinationPath 'OpenScope-qt-$VERSION.zip'")
echo "files:"; (cd "$OUT" && find . -type f | sort)
sha256sum "$OUT.zip"
