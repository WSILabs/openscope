#!/usr/bin/env bash
# Build a portable folder + OpenScope-<version>-windows-x86_64.zip: openscope.exe, libwsireader.dll, the Qt
# DLLs/plugins it actually loads (signed by The Qt Company) and the MSVC
# runtime (signed by Microsoft). Run after build.cmd.
#
#   QT_DIR=.../Qt/6.10.3/msvc2022_64 ./package.sh [version]
#
# The version defaults to the build's (OPENSCOPE_VERSION in CMake); a
# different one is refused, so the zip's name matches the exe's.
set -euo pipefail
cd "$(dirname "$0")"
BUILT="$(sed -n 's/^OPENSCOPE_VERSION:STRING=//p' build/CMakeCache.txt 2>/dev/null | tr -d '\r')"
if [ -z "$BUILT" ]; then
    echo "package.sh: no build/CMakeCache.txt with OPENSCOPE_VERSION (run build.cmd first)" >&2
    exit 1
fi
VERSION="${1:-$BUILT}"
if [ "$VERSION" != "$BUILT" ]; then
    echo "package.sh: asked for $VERSION but the build is $BUILT (configure with -DOPENSCOPE_VERSION=$VERSION)" >&2
    exit 1
fi
QT_DIR="${QT_DIR:-$HOME/tools/Qt/6.10.3/msvc2022_64}"
QT_DIR="$(cygpath -u "$QT_DIR" 2>/dev/null || echo "$QT_DIR")"  # CI passes a Windows path
VSWHERE="/c/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe"
if [ -z "${VS:-}" ] && [ -x "$VSWHERE" ]; then
    VS="$(cygpath -u "$("$VSWHERE" -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | tr -d '\r')")"
fi
OUT="build/OpenScope-$VERSION"
ZIP="build/OpenScope-$VERSION-windows-x86_64.zip"

# windeployqt copies the DirectX shader compiler (dxcompiler.dll, dxil.dll)
# from the Windows SDK named by a developer shell's WindowsSdkDir; outside one,
# point it at the newest installed SDK.
if [ -z "${WindowsSdkDir:-}" ]; then
    KITS="/c/Program Files (x86)/Windows Kits/10"
    SDKVER="$(ls -d "$KITS"/bin/10.* 2>/dev/null | sort -V | tail -1 | xargs -r -d '\n' basename)"
    if [ -n "$SDKVER" ]; then
        export WindowsSdkDir="$(cygpath -w "$KITS")\\" WindowsSDKVersion="$SDKVER\\"
    fi
fi

rm -rf "$OUT" "$ZIP"
mkdir -p "$OUT"
cp build/openscope.exe build/libwsireader.dll build/onnxruntime.dll build/wsitools.exe "$OUT/"
# Smart outline's models (CMake downloads them into build/models).
SAM_MODELS=(build/models/mobilesam_encoder.onnx build/models/mobilesam_decoder.onnx)
for f in "${SAM_MODELS[@]}"; do
    [ -f "$f" ] || { echo "package.sh: no $f (configure downloads it)" >&2; exit 1; }
done
mkdir -p "$OUT/models"
cp "${SAM_MODELS[@]}" "$OUT/models/"
# Portable by default: a data folder beside the exe holds the settings and
# autosaves (src/AppPaths.h).
mkdir -p "$OUT/data"
sed 's/$/\r/' > "$OUT/data/README.txt" <<'EOF'
OpenScope keeps its settings (WSILabs\OpenScope.ini) and annotation
autosaves (annotations\) in this folder, so they travel with it.

To move to a new version, copy this folder's contents into the new
version's data folder.

Without this folder, OpenScope uses the usual per-user places instead: the
registry (HKEY_CURRENT_USER\Software\WSILabs\OpenScope) and
%LOCALAPPDATA%\WSILabs\OpenScope.
EOF
"$QT_DIR/bin/windeployqt" --release --no-translations --no-system-d3d-compiler \
    --no-opengl-sw --no-compiler-runtime "$OUT/openscope.exe" >/dev/null
# windeployqt adds network/TLS/icon-engine plugins we never load, and a
# copy of Windows' own icuuc.dll (present since Windows 10 1903). Qt6Svg.dll
# stays: the toolbar icons are SVGs rendered by our own icon engine.
rm -rf "$OUT"/{Qt6Network.dll,icuuc.dll,generic,iconengines,networkinformation,tls}
# Of the image plugins, Snapshot writes JPEG (PNG and BMP are built into Qt).
find "$OUT/imageformats" -type f ! -name qjpeg.dll -delete
# VCToolsRedistDir is set by vcvars (and in CI by msvc-dev-cmd); otherwise
# look in the VS install. The CRT folder is VC143 for VS 2022, VC145 later.
if [ -n "${VCToolsRedistDir:-}" ]; then
    REDIST="$(cygpath -u "$VCToolsRedistDir" 2>/dev/null || echo "$VCToolsRedistDir")"
    CRT="$(ls -d "$REDIST"/x64/Microsoft.VC14*.CRT | tail -1)"
else
    CRT="$(ls -d "$VS"/VC/Redist/MSVC/*/x64/Microsoft.VC14*.CRT | tail -1)"
fi
cp "$CRT"/{msvcp140.dll,msvcp140_1.dll,msvcp140_2.dll,vcruntime140.dll,vcruntime140_1.dll} "$OUT/"

# Licenses: LICENSES\ and THIRD-PARTY-NOTICES.txt, as CMake assembles them
# beside the exe (from licenses/ and the archives' license files), so the
# app's notices and their links are the same in a dev build.
if [ ! -f build/THIRD-PARTY-NOTICES.txt ] || [ ! -d build/LICENSES ]; then
    echo "package.sh: no build/THIRD-PARTY-NOTICES.txt or build/LICENSES (configure with CMake first)" >&2
    exit 1
fi
cp -r build/LICENSES "$OUT/"
# THIRD-PARTY-NOTICES.txt: CMake fills in the template with this build's
# versions and libwsireader's components (the app shows the same file).
cp build/THIRD-PARTY-NOTICES.txt "$OUT/"

# Windows' own tar (bsdtar) writes the zip with forward slashes, which every
# unzip reads; Windows PowerShell 5.1's Compress-Archive writes backslashes.
(cd build && "${SYSTEMROOT:-/c/Windows}/System32/tar.exe" -a -c -f "$(basename "$ZIP")" "OpenScope-$VERSION")
echo "files:"; (cd "$OUT" && find . -type f | sort)
sha256sum "$ZIP"
