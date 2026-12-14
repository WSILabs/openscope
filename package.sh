#!/usr/bin/env bash
# Build a portable folder + zip: openscope-qt.exe, libwsireader.dll, the Qt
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
OUT="build/OpenScope-qt-$VERSION"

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

rm -rf "$OUT" "$OUT.zip"
mkdir -p "$OUT"
cp build/openscope-qt.exe build/libwsireader.dll build/onnxruntime.dll "$OUT/"
# Smart outline's models (CMake copies them into build/models when it has them).
SAM_MODELS=(build/models/mobilesam_encoder.onnx build/models/mobilesam_decoder.onnx)
if [ -f "${SAM_MODELS[0]}" ] && [ -f "${SAM_MODELS[1]}" ]; then
    mkdir -p "$OUT/models"
    cp "${SAM_MODELS[@]}" "$OUT/models/"
else
    echo "package.sh: warning: no MobileSAM models in build/models; smart outline won't run" >&2
fi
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

# Licenses: LICENSES\ and THIRD-PARTY-NOTICES.txt. libwsireader's come from its
# release archive (CMake stages them in build/libwsireader-licenses).
LIC="$OUT/LICENSES"
mkdir -p "$LIC"
cp licenses/Qt-LGPL-3.0.txt licenses/Qt-GPL-3.0.txt licenses/Apache-2.0.txt "$LIC/"
# ONNX Runtime and the label orientation model (CMake stages them in
# build/onnxruntime-licenses).
ORTLIC=build/onnxruntime-licenses
if [ ! -f "$ORTLIC/VERSION" ]; then
    echo "package.sh: no $ORTLIC (configure with CMake first)" >&2
    exit 1
fi
mkdir -p "$LIC/onnxruntime"
cp "$ORTLIC/LICENSE" "$LIC/onnxruntime/LICENSE.txt"
cp "$ORTLIC/ThirdPartyNotices.txt" "$ORTLIC/PP-LCNet_x1_0_doc_ori.txt" "$ORTLIC/MobileSAM.txt" "$LIC/onnxruntime/"
# wsi-annotations and the code vendored in it (CMake stages them in
# build/wsiannotations-licenses).
WALIC=build/wsiannotations-licenses
if [ ! -f "$WALIC/VERSION" ]; then
    echo "package.sh: no $WALIC (configure with CMake first)" >&2
    exit 1
fi
cp "$WALIC/clipper2-LICENSE.txt" "$LIC/Clipper2-LICENSE.txt"
mkdir -p "$LIC/wsi-annotations"
cp "$WALIC/LICENSE" "$LIC/wsi-annotations/LICENSE.txt"
cp "$WALIC/yyjson-LICENSE.txt" "$WALIC/pugixml-LICENSE.txt" "$LIC/wsi-annotations/"
cp resources/icons/LICENSE-FontAwesome.txt "$LIC/FontAwesome-LICENSE.txt"
WRLIC=build/libwsireader-licenses
if [ ! -f "$WRLIC/VERSION" ]; then
    echo "package.sh: no $WRLIC (configure with CMake first)" >&2
    exit 1
fi
mkdir -p "$LIC/libwsireader"
cp -r "$WRLIC"/{LICENSE,NOTICE,licenses} "$LIC/libwsireader/"
names() { for f in "$1"/*.txt; do [ -e "$f" ] && basename "$f" .txt; done | paste -sd, - | sed 's/,/, /g'; }
components="  libwsireader $(tr -d '\r\n' < "$WRLIC/VERSION"), from wsireader (LICENSE, NOTICE)
  Statically linked C libraries: $(names "$WRLIC/licenses/vcpkg")
  Go runtime and modules: $(names "$WRLIC/licenses/go")"
QT_VERSION="$(basename "$(dirname "$QT_DIR")")"   # .../Qt/6.10.3/msvc2022_64
COMPONENTS="$components" awk -v ortver="$(tr -d '\r\n' < "$ORTLIC/VERSION")" -v waver="$(tr -d '\r\n' < "$WALIC/VERSION")" -v ver="$VERSION" -v qt="$QT_VERSION" \
    -v qtminor="${QT_VERSION%.*}" -v qtmajor="${QT_VERSION%%.*}" '
    /^@LIBWSIREADER_COMPONENTS@$/ { print ENVIRON["COMPONENTS"]; next }
    { gsub(/@VERSION@/, ver); gsub(/@QT_VERSION@/, qt); gsub(/@QT_MINOR@/, qtminor);
      gsub(/@QT_MAJOR@/, qtmajor); gsub(/@WSIANNOTATIONS_VERSION@/, waver); gsub(/@ONNXRUNTIME_VERSION@/, ortver); print }' \
    licenses/THIRD-PARTY-NOTICES.txt | sed 's/$/\r/' > "$OUT/THIRD-PARTY-NOTICES.txt"

# Windows' own tar (bsdtar) writes the zip with forward slashes, which every
# unzip reads; Windows PowerShell 5.1's Compress-Archive writes backslashes.
(cd build && "${SYSTEMROOT:-/c/Windows}/System32/tar.exe" -a -c -f "OpenScope-qt-$VERSION.zip" "OpenScope-qt-$VERSION")
echo "files:"; (cd "$OUT" && find . -type f | sort)
sha256sum "$OUT.zip"
