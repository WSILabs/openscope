#!/usr/bin/env bash
# Collect the license files of everything statically linked into
# libopentile.dll: the C libraries (from the MSYS2 packages that own them, or
# the decode-only libavif prefix), the GCC/MinGW runtime, the Go standard
# library and the Go modules. Run in an MSYS2 MINGW64 shell after
# build-dll.sh, with the same AVIF_DECODE_PREFIX.
#
#   licenses/collect-libopentile.sh <out-dir>
#
# <out-dir>/<component>/... gets the license files, and <out-dir>/components.txt
# a "name version" line for each component, for THIRD-PARTY-NOTICES.txt.
set -euo pipefail
OUT="${1:?usage: collect-libopentile.sh <out-dir>}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$ROOT/third_party/libopentile"
rm -rf "$OUT"; mkdir -p "$OUT"
COMPONENTS="$OUT/components.txt"; : > "$COMPONENTS"
missing=0

if [ -n "${AVIF_DECODE_PREFIX:-}" ]; then
    export PKG_CONFIG_PATH="$AVIF_DECODE_PREFIX/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
fi
# Diagnostics: which .pc files and flags the build sees.
echo "PKG_CONFIG_PATH=${PKG_CONFIG_PATH:-}"
for m in libavif libwebp libturbojpeg; do
    echo "$m: $(pkg-config --path "$m" 2>&1)"
    echo "  $(pkg-config --static --libs "$m" 2>&1)"
done
[ -n "${AVIF_DECODE_PREFIX:-}" ] && { echo "avif-decode tree:"; find "$(cygpath -u "$AVIF_DECODE_PREFIX")" -maxdepth 3 | head -30; }

# The pkg-config modules libopentile.go and opentile-go's cgo files ask for
# (htj2k is built out with -tags nohtj2k).
MODULES="lcms2 libturbojpeg libopenjp2 libjxl libjxl_threads libavif libwebp"
# What gcc and Go's linker add on their own.
RUNTIME_LIBS="stdc++ gcc gcc_eh pthread winpthread mingw32 mingwex moldname msvcrt"
libs="$(pkg-config --static --libs-only-l $MODULES | tr ' ' '\n' | sed -n 's/^-l//p')"

declare -A seen_pkg=()
avif_done=0
for lib in $libs $RUNTIME_LIBS; do
    a="$(gcc -print-file-name="lib$lib.a")"
    [ -f "$a" ] || continue  # a Windows import library or not static: nothing linked in
    a="$(cygpath -u "$a")"
    if [ -n "${AVIF_DECODE_PREFIX:-}" ] && [[ "$a" == "$(cygpath -u "$AVIF_DECODE_PREFIX")"/* ]]; then
        if [ $avif_done = 0 ]; then
            avif_done=1
            mkdir -p "$OUT/libavif"
            cp "$AVIF_DECODE_PREFIX"/share/licenses/libavif/* "$OUT/libavif/"
            echo "libavif $(pkg-config --modversion libavif) (decode-only build, dav1d)" >> "$COMPONENTS"
        fi
        continue
    fi
    pkg="$(pacman -Qoq "$a" 2>/dev/null || true)"
    [ -n "$pkg" ] || { echo "warning: no package owns $a" >&2; continue; }
    # Windows' own import libraries (kernel32, ws2_32, ...) come from the CRT
    # package; it is listed through the runtime libraries anyway.
    [ -n "${seen_pkg[$pkg]:-}" ] && continue
    seen_pkg[$pkg]=1
    name="${pkg#mingw-w64-x86_64-}"
    version="$(pacman -Q "$pkg" | cut -d' ' -f2)"
    files="$(pacman -Qlq "$pkg" | grep '/share/licenses/.' | grep -v '/$' || true)"
    if [ -z "$files" ]; then
        echo "warning: $pkg installs no license files" >&2
        echo "$name $version (MSYS2 package installs no license file; see its upstream)" >> "$COMPONENTS"
        missing=$((missing + 1))
        continue
    fi
    mkdir -p "$OUT/$name"
    while IFS= read -r f; do cp "$f" "$OUT/$name/"; done <<< "$files"
    echo "$name $version" >> "$COMPONENTS"
done

# Go: the standard library and every module in the build.
GOROOT="$(go env GOROOT)"
mkdir -p "$OUT/go"
# Go's own install keeps LICENSE in GOROOT; MSYS2's package moves it to
# /mingw64/share/licenses/go.
go_lic=""
for d in "$GOROOT" "$(cygpath -u "$GOROOT")/../../share/licenses/go" /mingw64/share/licenses/go; do
    [ -f "$d/LICENSE" ] && { go_lic="$d"; break; }
done
[ -n "$go_lic" ] || { echo "error: can't find Go's LICENSE (GOROOT=$GOROOT)" >&2; exit 1; }
cp "$go_lic/LICENSE" "$OUT/go/"
[ -f "$go_lic/PATENTS" ] && cp "$go_lic/PATENTS" "$OUT/go/"
echo "Go standard library and runtime $(go env GOVERSION)" >> "$COMPONENTS"
(cd "$SRC" && CGO_ENABLED=1 go list -tags nohtj2k -deps \
    -f '{{with .Module}}{{if not .Main}}{{.Path}} {{.Version}} {{.Dir}}{{end}}{{end}}' . ) \
    | sort -u | while read -r path version dir; do
        name="$(echo "$path" | tr '/' '_')"
        mkdir -p "$OUT/$name"
        found=0
        for f in "$dir"/LICENSE* "$dir"/LICENCE* "$dir"/COPYING* "$dir"/NOTICE* "$dir"/PATENTS*; do
            [ -f "$f" ] && { cp "$f" "$OUT/$name/"; found=1; }
        done
        [ $found = 1 ] || { echo "warning: $path has no license file" >&2; }
        echo "$path $version (Go module)" >> "$COMPONENTS"
    done

sort -o "$COMPONENTS" "$COMPONENTS"
echo "collected:"; cat "$COMPONENTS"
[ $missing = 0 ] || echo "warning: $missing package(s) without license files" >&2
