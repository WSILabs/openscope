# wsiannotations: annotation file I/O (the canonical model, spec 1.1, and the
# vendor formats), linked as its C++ library, wsiannotations_core
# (https://github.com/WSILabs/wsiannotations). Configure fetches the pinned
# commit with git; the repository is public, so no credentials are needed.
#
# To build against a local checkout instead (to try a change to the library),
# set WSIANNOTATIONS_SOURCE_DIR to it.
#
# Its Clipper2 (3.0.0, from PolyClipping, which continues the archived
# original) is the one our geometry code uses too: the target
# `clipper2`. Linking a second static copy would clash.

# Release v0.1.8: spec 1.1, PolyForm Noncommercial 1.0.0, Clipper2 3.0.0.
set(WSIANNOTATIONS_RELEASE "0.1.8")
set(WSIANNOTATIONS_COMMIT "ce6498bc0d3566b8f94ac1969664c5022540f154")
set(WSIANNOTATIONS_SPEC "1.1")  # the spec version it writes (kSpecVersion)

set(WSIANNOTATIONS_SOURCE_DIR "" CACHE PATH
    "Local wsiannotations checkout; empty = fetch ${WSIANNOTATIONS_RELEASE} (${WSIANNOTATIONS_COMMIT})")

if(CMAKE_VERSION VERSION_LESS 3.28)
    message(FATAL_ERROR "wsiannotations: CMake 3.28 or newer is needed (FetchContent's EXCLUDE_FROM_ALL)")
endif()

# Just the static C++ libraries: no tests, and no shared C API.
set(WSIANNOTATIONS_TESTS OFF)
set(WSIANNOTATIONS_SHARED OFF)

include(FetchContent)
if(WSIANNOTATIONS_SOURCE_DIR)
    set(FETCHCONTENT_SOURCE_DIR_WSIANNOTATIONS "${WSIANNOTATIONS_SOURCE_DIR}")
endif()
FetchContent_Declare(wsiannotations
    GIT_REPOSITORY "https://github.com/WSILabs/wsiannotations.git"
    GIT_TAG "${WSIANNOTATIONS_COMMIT}"
    # Only what we link gets built (and nothing of it is installed).
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(wsiannotations)

foreach(_t wsiannotations_core clipper2)
    if(NOT TARGET ${_t})
        message(FATAL_ERROR "wsiannotations: ${wsiannotations_SOURCE_DIR} defines no target ${_t}")
    endif()
endforeach()

# Its license and its vendored code's, and the version, for package.sh.
set(_wa_lic "${CMAKE_BINARY_DIR}/wsiannotations-licenses")
file(REMOVE_RECURSE "${_wa_lic}")
file(COPY "${wsiannotations_SOURCE_DIR}/LICENSE" DESTINATION "${_wa_lic}")
foreach(_dep clipper2 yyjson pugixml)
    file(GLOB _f "${wsiannotations_SOURCE_DIR}/third_party/${_dep}/LICENSE*")
    if(_f)
        list(GET _f 0 _f)
        file(COPY_FILE "${_f}" "${_wa_lic}/${_dep}-LICENSE.txt")
    endif()
endforeach()
if(WSIANNOTATIONS_SOURCE_DIR)
    file(WRITE "${_wa_lic}/VERSION" "${WSIANNOTATIONS_SOURCE_DIR} (local checkout)\n")
else()
    file(WRITE "${_wa_lic}/VERSION" "${WSIANNOTATIONS_RELEASE} (${WSIANNOTATIONS_COMMIT}, spec ${WSIANNOTATIONS_SPEC})\n")
endif()

# The library's conformance corpus, for the tests.
set(WSIANNOTATIONS_CORPUS "${wsiannotations_SOURCE_DIR}/corpus")
