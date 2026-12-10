# libopentile: opentile-go's C API, used only as a released binary
# (https://github.com/WSILabs/opentile-go/releases). Configure downloads the
# pinned Windows archive and checks its SHA-256; nothing here builds it.
#
# To try another build (a pre-release, or a CI artifact), unpack its archive
# and set LIBOPENTILE_ROOT to the folder holding bin/, lib/ and include/.
#
# Defines the imported target `opentile` and LIBOPENTILE_DLL (to copy next to
# executables), and stages the archive's LICENSE, NOTICE and licenses/ in
# <build>/libopentile-licenses, with its version in VERSION, for package.sh.

set(LIBOPENTILE_VERSION "v0.67.0")
set(LIBOPENTILE_SHA256 "e7bc08f8d4694a3c59e2eee289609dec20f88afe14d799b01c055c2e45530b74")

set(LIBOPENTILE_ROOT "" CACHE PATH
    "Unpacked libopentile release (bin/, lib/, include/); empty = download ${LIBOPENTILE_VERSION}")

if(NOT LIBOPENTILE_ROOT)
    include(FetchContent)
    FetchContent_Declare(libopentile
        URL "https://github.com/WSILabs/opentile-go/releases/download/${LIBOPENTILE_VERSION}/libopentile-${LIBOPENTILE_VERSION}-windows-x86_64.zip"
        URL_HASH "SHA256=${LIBOPENTILE_SHA256}"
        # Extraction time, not the archive's: zip times are local times with
        # no zone, so a zip made on a UTC runner can be dated in the future
        # here, and Ninja would rebuild everything until then.
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
    FetchContent_MakeAvailable(libopentile)
    set(_ot_root "${libopentile_SOURCE_DIR}")
else()
    set(_ot_root "${LIBOPENTILE_ROOT}")
endif()

foreach(_f bin/libopentile.dll lib/libopentile.lib include/opentile.h)
    if(NOT EXISTS "${_ot_root}/${_f}")
        message(FATAL_ERROR "libopentile: ${_ot_root} has no ${_f} (expected an unpacked release archive)")
    endif()
endforeach()

add_library(opentile SHARED IMPORTED)
set_target_properties(opentile PROPERTIES
    IMPORTED_IMPLIB "${_ot_root}/lib/libopentile.lib"
    IMPORTED_LOCATION "${_ot_root}/bin/libopentile.dll"
    INTERFACE_INCLUDE_DIRECTORIES "${_ot_root}/include")
set(LIBOPENTILE_DLL "${_ot_root}/bin/libopentile.dll")

set(_ot_lic "${CMAKE_BINARY_DIR}/libopentile-licenses")
file(REMOVE_RECURSE "${_ot_lic}")
file(COPY "${_ot_root}/LICENSE" "${_ot_root}/NOTICE" "${_ot_root}/licenses" DESTINATION "${_ot_lic}")
if(LIBOPENTILE_ROOT)
    get_filename_component(_ot_name "${LIBOPENTILE_ROOT}" NAME)
    file(WRITE "${_ot_lic}/VERSION" "${_ot_name} (local archive)\n")
else()
    file(WRITE "${_ot_lic}/VERSION" "${LIBOPENTILE_VERSION}\n")
endif()
