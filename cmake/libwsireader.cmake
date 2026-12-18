# libwsireader: wsireader's C API, used only as a released binary
# (https://github.com/WSILabs/wsireader/releases). Configure downloads the
# pinned Windows archive and checks its SHA-256; nothing here builds it.
#
# To try another build (a pre-release, or a CI artifact), unpack its archive
# and set LIBWSIREADER_ROOT to the folder holding bin/, lib/ and include/.
#
# Defines the imported target `wsireader` and LIBWSIREADER_DLL (to copy next to
# executables), and stages the archive's LICENSE, NOTICE and licenses/ in
# <build>/libwsireader-licenses, with its version in VERSION, for package.sh.

set(LIBWSIREADER_VERSION "v0.84.0")
set(LIBWSIREADER_SHA256 "74a952820f3cb7ba81067d800da252aff337ba75166571fc52a64a9f31c86399")

set(LIBWSIREADER_ROOT "" CACHE PATH
    "Unpacked libwsireader release (bin/, lib/, include/); empty = download ${LIBWSIREADER_VERSION}")

if(NOT LIBWSIREADER_ROOT)
    include(FetchContent)
    FetchContent_Declare(libwsireader
        URL "https://github.com/WSILabs/wsireader/releases/download/${LIBWSIREADER_VERSION}/libwsireader-${LIBWSIREADER_VERSION}-windows-x86_64.zip"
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

foreach(_f bin/libwsireader.dll lib/libwsireader.lib include/wsireader.h)
    if(NOT EXISTS "${_wr_root}/${_f}")
        message(FATAL_ERROR "libwsireader: ${_wr_root} has no ${_f} (expected an unpacked release archive)")
    endif()
endforeach()

add_library(wsireader SHARED IMPORTED)
set_target_properties(wsireader PROPERTIES
    IMPORTED_IMPLIB "${_wr_root}/lib/libwsireader.lib"
    IMPORTED_LOCATION "${_wr_root}/bin/libwsireader.dll"
    INTERFACE_INCLUDE_DIRECTORIES "${_wr_root}/include")
set(LIBWSIREADER_DLL "${_wr_root}/bin/libwsireader.dll")

set(_wr_lic "${CMAKE_BINARY_DIR}/libwsireader-licenses")
file(REMOVE_RECURSE "${_wr_lic}")
file(COPY "${_wr_root}/LICENSE" "${_wr_root}/NOTICE" "${_wr_root}/licenses" DESTINATION "${_wr_lic}")
if(LIBWSIREADER_ROOT)
    get_filename_component(_wr_name "${LIBWSIREADER_ROOT}" NAME)
    file(WRITE "${_wr_lic}/VERSION" "${_wr_name} (local archive)\n")
else()
    file(WRITE "${_wr_lic}/VERSION" "${LIBWSIREADER_VERSION}\n")
endif()
