#!/bin/sh
# Build libopentile.dll: opentile-go + codecs + lcms2 in one self-contained
# DLL with a C API (opentile.h), for MSVC callers such as openscope-qt. Run in
# an MSYS2 MINGW64 shell. Everything except Windows system DLLs is linked
# statically (pkg-config --static flags, -extldflags=-static), so the C++
# runtime inside never meets the caller's.
#
# MSVC also needs an import library; make it from libopentile.def with:
#   lib /def:libopentile.def /machine:x64 /out:libopentile.lib
set -eu
cd "$(dirname "$0")"
export CGO_ENABLED=1
CACHE_ROOT="${GOCACHE:-$(go env GOCACHE)}"
AVIF_DECODE_PREFIX="${AVIF_DECODE_PREFIX:-C:/Users/Cornish/tools/avif-decode}"
if [ -f "$AVIF_DECODE_PREFIX/lib/pkgconfig/libavif.pc" ]; then
    export PKG_CONFIG_PATH="$AVIF_DECODE_PREFIX/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
fi
(cd tools/pkgconfig-static && go build -o ../../pkg-config-static.exe .)
wrapper="$(pwd)/pkg-config-static.exe"
if command -v cygpath >/dev/null 2>&1; then
    wrapper="$(cygpath -w "$wrapper")"
fi
PKG_CONFIG="$wrapper" GOCACHE="$CACHE_ROOT/libopentile-dll" \
    go build -a -buildmode=c-shared -tags nohtj2k -trimpath \
    -ldflags "-s -w -extldflags=-static" -o libopentile.dll .
rm -f libopentile.h  # Go's generated header; use opentile.h
ls -la libopentile.dll
