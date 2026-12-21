# wsitools: the whole-slide CLI that Extract Region runs (src/Extract.h), used
# only as a released binary (https://github.com/WSILabs/wsitools/releases).
# Configure downloads the pinned Windows archive and checks its SHA-256;
# wsitools.exe is copied next to the executables.
#
# To try another build, set WSITOOLS_ROOT to a folder holding wsitools.exe,
# LICENSE and licenses/ (an unpacked release archive).
#
# Defines WSITOOLS_EXE and stages the archive's LICENSE and licenses/ in
# <build>/wsitools-licenses, with its version in VERSION, for package.sh.

set(WSITOOLS_VERSION "v0.39.0")
set(WSITOOLS_SHA256 "7c9681bed09ed0dd489e0fbedd4bf1c48dd5e24b55f8264ea2008ea94354e29e")

set(WSITOOLS_ROOT "" CACHE PATH
    "Unpacked wsitools release (wsitools.exe, LICENSE, licenses/); empty = download ${WSITOOLS_VERSION}")

if(NOT WSITOOLS_ROOT)
    include(FetchContent)
    FetchContent_Declare(wsitools
        URL "https://github.com/WSILabs/wsitools/releases/download/${WSITOOLS_VERSION}/wsitools-windows-amd64.zip"
        URL_HASH "SHA256=${WSITOOLS_SHA256}"
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
    FetchContent_MakeAvailable(wsitools)
    set(_wt_root "${wsitools_SOURCE_DIR}")
else()
    set(_wt_root "${WSITOOLS_ROOT}")
endif()

foreach(_f wsitools.exe LICENSE licenses)
    if(NOT EXISTS "${_wt_root}/${_f}")
        message(FATAL_ERROR "wsitools: ${_wt_root} has no ${_f} (expected an unpacked release archive)")
    endif()
endforeach()
set(WSITOOLS_EXE "${_wt_root}/wsitools.exe")

set(_wt_lic "${CMAKE_BINARY_DIR}/wsitools-licenses")
file(REMOVE_RECURSE "${_wt_lic}")
file(COPY "${_wt_root}/LICENSE" "${_wt_root}/licenses" DESTINATION "${_wt_lic}")
if(WSITOOLS_ROOT)
    get_filename_component(_wt_name "${WSITOOLS_ROOT}" NAME)
    file(WRITE "${_wt_lic}/VERSION" "${_wt_name} (local build)\n")
else()
    file(WRITE "${_wt_lic}/VERSION" "${WSITOOLS_VERSION}\n")
endif()
