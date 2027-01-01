# libwsireader: wsireader's C API, used only as a released binary
# (https://github.com/WSILabs/wsireader/releases). Configure downloads the
# pinned archive for this platform (Windows x86_64, macOS arm64, Linux
# x86_64) and checks its SHA-256; nothing here builds it.
#
# To try another build (a pre-release, or a CI artifact), unpack its archive
# and set LIBWSIREADER_ROOT to the folder holding bin/, lib/ and include/.
#
# Defines the imported target `wsireader` and LIBWSIREADER_DLL (the shared
# library to ship: .dll, .dylib or .so), and stages the archive's LICENSE, NOTICE and licenses/ in
# <build>/libwsireader-licenses, with its version in VERSION, for package.sh.

set(LIBWSIREADER_VERSION "v0.106.0")
if(WIN32)
    set(_wr_asset "windows-x86_64.zip")
    set(LIBWSIREADER_SHA256 "25d15a3c970d7fe0563d6b373501bb7a64db65a94791ffdb0ce9127ae36780fd")
    set(_wr_lib "bin/libwsireader.dll")
elseif(APPLE)
    set(_wr_asset "macos-arm64.tar.gz")
    set(LIBWSIREADER_SHA256 "33c356b80f567a10a55e70a4f9ff378c90e613c1a3caeffd3d5bf33ddc6e46bf")
    set(_wr_lib "lib/libwsireader.dylib")
else()
    set(_wr_asset "linux-x86_64.tar.gz")
    set(LIBWSIREADER_SHA256 "5815a382f697880d50867c276358bdf12e3097199a41d95b8501edbd2d534010")
    set(_wr_lib "lib/libwsireader.so")
endif()

set(LIBWSIREADER_ROOT "" CACHE PATH
    "Unpacked libwsireader release (bin/, lib/, include/); empty = download ${LIBWSIREADER_VERSION}")

if(NOT LIBWSIREADER_ROOT)
    include(FetchContent)
    FetchContent_Declare(libwsireader
        URL "https://github.com/WSILabs/wsireader/releases/download/${LIBWSIREADER_VERSION}/libwsireader-${LIBWSIREADER_VERSION}-${_wr_asset}"
        URL_HASH "SHA256=${LIBWSIREADER_SHA256}"
        # Extraction time, not the archive's: zip times are local times with
        # no zone, so a zip made on a UTC runner can be dated in the future
        # here, and Ninja would rebuild everything until then.
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
    FetchContent_MakeAvailable(libwsireader)
    set(_wr_root "${libwsireader_SOURCE_DIR}")
else()
    set(_wr_root "${LIBWSIREADER_ROOT}")
endif()

set(_wr_need ${_wr_lib} include/wsireader.h)
if(WIN32)
    list(APPEND _wr_need lib/libwsireader.lib)
endif()
foreach(_f ${_wr_need})
    if(NOT EXISTS "${_wr_root}/${_f}")
        message(FATAL_ERROR "libwsireader: ${_wr_root} has no ${_f} (expected an unpacked release archive)")
    endif()
endforeach()

add_library(wsireader SHARED IMPORTED)
set_target_properties(wsireader PROPERTIES
    IMPORTED_LOCATION "${_wr_root}/${_wr_lib}"
    INTERFACE_INCLUDE_DIRECTORIES "${_wr_root}/include")
if(WIN32)
    set_target_properties(wsireader PROPERTIES IMPORTED_IMPLIB "${_wr_root}/lib/libwsireader.lib")
endif()
set(LIBWSIREADER_DLL "${_wr_root}/${_wr_lib}")

set(_wr_lic "${CMAKE_BINARY_DIR}/libwsireader-licenses")
file(REMOVE_RECURSE "${_wr_lic}")
file(COPY "${_wr_root}/LICENSE" "${_wr_root}/NOTICE" "${_wr_root}/licenses" DESTINATION "${_wr_lic}")
if(LIBWSIREADER_ROOT)
    get_filename_component(_wr_name "${LIBWSIREADER_ROOT}" NAME)
    file(WRITE "${_wr_lic}/VERSION" "${_wr_name} (local archive)\n")
else()
    file(WRITE "${_wr_lic}/VERSION" "${LIBWSIREADER_VERSION}\n")
endif()
