# wsitools: the whole-slide CLI that Extract Region runs (src/Extract.h), used
# only as a released binary (https://github.com/WSILabs/wsitools/releases).
# Configure downloads the pinned archive for this platform and checks its
# SHA-256; wsitools(.exe) is copied next to the executables.
#
# To try another build, set WSITOOLS_ROOT to a folder holding wsitools(.exe),
# LICENSE and licenses/ (an unpacked release archive).
#
# Defines WSITOOLS_EXE and stages the archive's LICENSE and licenses/ in
# <build>/wsitools-licenses, with its version in VERSION, for package.sh.

set(WSITOOLS_VERSION "v0.52.0")
if(WIN32)
    set(_wt_asset "windows-amd64.zip")
    set(WSITOOLS_SHA256 "01c324d7e1b350fef4942b83c8468a417aaf225877afca8d8530a6a4f920a3cb")
    set(_wt_exe "wsitools.exe")
elseif(APPLE)
    set(_wt_asset "darwin-arm64.tar.gz")
    set(WSITOOLS_SHA256 "0ea854c8fbce4cc241c4daf4f00b3b4e9cdbcfba4a6b01dfb21dc0230fa9447c")
    set(_wt_exe "wsitools")
else()
    set(_wt_asset "linux-amd64.tar.gz")
    set(WSITOOLS_SHA256 "dcff4ffced759fccfdde51e560d9a83dc45bbcd7c1a16f830cd51ff45ac6cad8")
    set(_wt_exe "wsitools")
endif()

set(WSITOOLS_ROOT "" CACHE PATH
    "Unpacked wsitools release (wsitools(.exe), LICENSE, licenses/); empty = download ${WSITOOLS_VERSION}")

if(NOT WSITOOLS_ROOT)
    include(FetchContent)
    FetchContent_Declare(wsitools
        URL "https://github.com/WSILabs/wsitools/releases/download/${WSITOOLS_VERSION}/wsitools-${_wt_asset}"
        URL_HASH "SHA256=${WSITOOLS_SHA256}"
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
    FetchContent_MakeAvailable(wsitools)
    set(_wt_root "${wsitools_SOURCE_DIR}")
else()
    set(_wt_root "${WSITOOLS_ROOT}")
endif()

foreach(_f ${_wt_exe} LICENSE licenses)
    if(NOT EXISTS "${_wt_root}/${_f}")
        message(FATAL_ERROR "wsitools: ${_wt_root} has no ${_f} (expected an unpacked release archive)")
    endif()
endforeach()
set(WSITOOLS_EXE "${_wt_root}/${_wt_exe}")

set(_wt_lic "${CMAKE_BINARY_DIR}/wsitools-licenses")
file(REMOVE_RECURSE "${_wt_lic}")
file(COPY "${_wt_root}/LICENSE" "${_wt_root}/licenses" DESTINATION "${_wt_lic}")
if(WSITOOLS_ROOT)
    get_filename_component(_wt_name "${WSITOOLS_ROOT}" NAME)
    file(WRITE "${_wt_lic}/VERSION" "${_wt_name} (local build)\n")
else()
    file(WRITE "${_wt_lic}/VERSION" "${WSITOOLS_VERSION}\n")
endif()
