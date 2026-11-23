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
QT_DIR="$(cygpath -u "$QT_DIR" 2>/dev/null || echo "$QT_DIR")"  # CI passes a Windows path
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
# VCToolsRedistDir is set by vcvars (and in CI by msvc-dev-cmd); otherwise
# look in the VS install. The CRT folder is VC143 for VS 2022, VC145 later.
if [ -n "${VCToolsRedistDir:-}" ]; then
    REDIST="$(cygpath -u "$VCToolsRedistDir" 2>/dev/null || echo "$VCToolsRedistDir")"
    CRT="$(ls -d "$REDIST"/x64/Microsoft.VC14*.CRT | tail -1)"
else
    CRT="$(ls -d "$VS"/VC/Redist/MSVC/*/x64/Microsoft.VC14*.CRT | tail -1)"
fi
cp "$CRT"/{msvcp140.dll,msvcp140_1.dll,msvcp140_2.dll,vcruntime140.dll,vcruntime140_1.dll} "$OUT/"

# Licenses: LICENSES\ and THIRD-PARTY-NOTICES.txt. libopentile's components
# come from licenses/collect-libopentile.sh (CI runs it after building the
# DLL into build/licenses-libopentile); without that, say so in the notices.
LIC="$OUT/LICENSES"
mkdir -p "$LIC"
cp licenses/Qt-LGPL-3.0.txt licenses/Qt-GPL-3.0.txt "$LIC/"
cp third_party/clipper2/LICENSE "$LIC/Clipper2-LICENSE.txt"
cp resources/icons/LICENSE-FontAwesome.txt "$LIC/FontAwesome-LICENSE.txt"
COLLECTED="${LIBOPENTILE_LICENSES:-build/licenses-libopentile}"
if [ -f "$COLLECTED/components.txt" ]; then
    mkdir -p "$LIC/libopentile"
    cp -r "$COLLECTED"/. "$LIC/libopentile/"
    rm "$LIC/libopentile/components.txt"
    components="$(sed 's/^/  /' "$COLLECTED/components.txt")"
else
    echo "package.sh: warning: no $COLLECTED/components.txt; libopentile's licenses are not included" >&2
    components="  (not collected for this build: run licenses/collect-libopentile.sh)"
fi
QT_VERSION="$(basename "$(dirname "$QT_DIR")")"   # .../Qt/6.10.3/msvc2022_64
COMPONENTS="$components" awk -v ver="$VERSION" -v qt="$QT_VERSION" \
    -v qtminor="${QT_VERSION%.*}" -v qtmajor="${QT_VERSION%%.*}" '
    /^@LIBOPENTILE_COMPONENTS@$/ { print ENVIRON["COMPONENTS"]; next }
    { gsub(/@VERSION@/, ver); gsub(/@QT_VERSION@/, qt); gsub(/@QT_MINOR@/, qtminor);
      gsub(/@QT_MAJOR@/, qtmajor); print }' \
    licenses/THIRD-PARTY-NOTICES.txt | sed 's/$/\r/' > "$OUT/THIRD-PARTY-NOTICES.txt"

# Windows' own tar (bsdtar) writes the zip with forward slashes, which every
# unzip reads; Windows PowerShell 5.1's Compress-Archive writes backslashes.
(cd build && "${SYSTEMROOT:-/c/Windows}/System32/tar.exe" -a -c -f "OpenScope-qt-$VERSION.zip" "OpenScope-qt-$VERSION")
echo "files:"; (cd "$OUT" && find . -type f | sort)
sha256sum "$OUT.zip"
