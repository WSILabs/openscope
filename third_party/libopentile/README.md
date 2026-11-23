# libopentile (vendored)

A temporary copy of `libopentile/` from WSILabs/openscope-native at
`bf13a9bc7adb0e32a7542d28566249a794b6a21f` (2026-11-20), so the release
workflow can build libopentile.dll without access to that private repo.
`build.sh` (the static archives for the Rust viewer) was left out.

libopentile is moving to opentile-go; when it does, delete this folder and
build from there. Until then, changes made in openscope-native need copying
here by hand.

Build (MSYS2 MINGW64 shell; see openscope-native `docs/building.md` for the
codecs and the decode-only libavif):

    AVIF_DECODE_PREFIX=<prefix> ./build-dll.sh
    lib /def:libopentile.def /machine:x64 /out:libopentile.lib   # MSVC prompt

then configure openscope-qt with `-DLIBOPENTILE_DIR=<this folder>`.
