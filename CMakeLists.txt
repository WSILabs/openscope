cmake_minimum_required(VERSION 3.21)
project(openscope VERSION 0.0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# QRhi (Qt's GPU abstraction) is semi-public: its headers come with GuiPrivate,
# and its API may change between Qt minor versions.
find_package(Qt6 6.7 REQUIRED COMPONENTS Core Gui GuiPrivate Widgets Svg ShaderTools)
qt_standard_project_setup()

# The platforms the pinned dependencies (below) are downloaded for.
if(APPLE)
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "" FORCE)
    endif()
    if(NOT CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
        message(FATAL_ERROR "macOS builds are arm64 only (CMAKE_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES})")
    endif()
elseif(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|x86_64)$")
    message(FATAL_ERROR "Windows and Linux builds are x86_64 only (this is ${CMAKE_SYSTEM_PROCESSOR})")
endif()

# libwsireader (wsireader's C API): the pinned release, downloaded.
include(cmake/libwsireader.cmake)

# wsiannotations: annotation file I/O, and Clipper2 3.0.0 (Boost license),
# the polygon booleans and offsetting our geometry code uses too.
include(cmake/wsiannotations.cmake)

# ONNX Runtime and the label orientation model (see the file).
include(cmake/onnxruntime.cmake)

# wsitools (the CLI Extract Region runs): the pinned release, downloaded.
include(cmake/wsitools.cmake)

# Everything but main() goes in a static library shared with the tests.
qt_add_library(openscope_core STATIC
    src/AboutDialog.cpp src/AboutDialog.h
    src/Annotations.cpp src/Annotations.h
    src/AnnotationIO.cpp src/AnnotationIO.h
    src/AnnotationTools.cpp src/AnnotationTools.h
    src/AppPaths.cpp src/AppPaths.h
    src/Extract.cpp src/Extract.h
    src/ExtractDialog.cpp src/ExtractDialog.h
    src/Snapshot.cpp src/Snapshot.h
    src/SnapshotDialog.cpp src/SnapshotDialog.h
    src/Autosave.cpp src/Autosave.h
    src/ViewRotation.h
    src/DisplayCache.cpp src/DisplayCache.h
    src/Geometry.cpp src/Geometry.h
    src/PropertiesPanel.cpp src/PropertiesPanel.h
    src/SelectEdit.cpp src/SelectEdit.h
    src/AreaEdit.cpp src/AreaEdit.h
    src/Operations.cpp src/Operations.h
    src/RecentTools.h
    src/SlideInfoDialog.cpp src/SlideInfoDialog.h
    src/ImageViewer.cpp src/ImageViewer.h
    src/LayerClassPanels.cpp src/LayerClassPanels.h
    src/VisibilityEye.cpp src/VisibilityEye.h
    src/Bench.cpp src/Bench.h
    src/CrashHandler.cpp src/CrashHandler.h
    src/Icons.cpp src/Icons.h
    src/LabelOrientation.cpp src/LabelOrientation.h
    src/MainWindow.cpp src/MainWindow.h
    src/Sam.cpp src/Sam.h
    src/ChannelsPanel.cpp src/ChannelsPanel.h
    src/ChannelProbe.cpp src/ChannelProbe.h
    src/GpuMemory.cpp src/GpuMemory.h
    src/Slide.cpp src/Slide.h
    src/SlideGallery.cpp src/SlideGallery.h
    src/SlideLayerPainter.cpp src/SlideLayerPainter.h
    src/SlideView.cpp src/SlideView.h
    src/TileLoader.cpp src/TileLoader.h
    src/ToolOptionsBar.cpp src/ToolOptionsBar.h
    src/Tissue.cpp src/Tissue.h
    src/TissueDialog.cpp src/TissueDialog.h
    src/Wand.cpp src/Wand.h
)
target_include_directories(openscope_core PUBLIC src)
# For Help > About: which wsiannotations this build has.
if(WSIANNOTATIONS_SOURCE_DIR)
    set(_wa_about "local checkout")
else()
    string(SUBSTRING "${WSIANNOTATIONS_COMMIT}" 0 7 _wa_about)
    set(_wa_about "${WSIANNOTATIONS_RELEASE} (${_wa_about}, spec ${WSIANNOTATIONS_SPEC})")
endif()
target_compile_definitions(openscope_core PRIVATE OPENSCOPE_WSIANNOTATIONS_VERSION="${_wa_about}")
qt_add_shaders(openscope_core "shaders"
    PREFIX "/shaders"
    FILES shaders/tile.vert shaders/tile.frag shaders/channel.vert shaders/channel.frag
)
# Toolbar icons: Font Awesome Free 7.3.1 SVGs (CC BY 4.0), as in wsi-viewer.
file(GLOB ICON_FILES RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" resources/icons/*.svg)
qt_add_resources(openscope_core "icons"
    PREFIX "/icons"
    BASE "resources/icons"
    FILES ${ICON_FILES}
)
# The app icon as SVG (About), from the same source as openscope.ico.
qt_add_resources(openscope_core "appicon"
    PREFIX "/app"
    BASE "resources"
    FILES resources/openscope.svg
)
# The label orientation model (cmake/onnxruntime.cmake).
qt_add_resources(openscope_core "models"
    PREFIX "/models"
    BASE "${CMAKE_BINARY_DIR}/models"
    BIG_RESOURCES
    FILES "${DOC_ORI_MODEL}"
)
target_link_libraries(openscope_core PUBLIC Qt6::Widgets Qt6::Gui Qt6::GuiPrivate Qt6::Svg wsireader clipper2 wsiannotations_core onnxruntime)

if(MSVC)
    target_compile_options(openscope_core PUBLIC /W4 /permissive- /utf-8 /Zi)
    target_link_libraries(openscope_core PUBLIC dbghelp dxgi)
endif()

# The release version (CI passes the tag's, e.g. 0.1.0 or 0.1.0-rc1): shown in
# About and --version, and in the exe's version resource.
set(OPENSCOPE_VERSION "${PROJECT_VERSION}" CACHE STRING "Version shown in the app and the exe's properties")
if(NOT OPENSCOPE_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)")
    message(FATAL_ERROR "OPENSCOPE_VERSION=${OPENSCOPE_VERSION} doesn't start with major.minor.patch")
endif()
set(OPENSCOPE_VERSION_NUMERIC "${CMAKE_MATCH_1},${CMAKE_MATCH_2},${CMAKE_MATCH_3},0")
set(OPENSCOPE_VERSION_SHORT "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.${CMAKE_MATCH_3}")

# THIRD-PARTY-NOTICES.txt beside the exe (Help > About shows it; package.sh
# ships it): licenses/THIRD-PARTY-NOTICES.txt with this build's versions
# and libwsireader's components filled in.
# The license files under libwsireader's licenses/<group>/, as lines of
# "    name   LICENSES\libwsireader\licenses\<group>\<file>" (a folder per
# component holding LICENSE, or a .txt per component).
function(_notice_lines base group out)
    set(_root "${CMAKE_BINARY_DIR}/${base}-licenses/licenses/${group}")
    file(GLOB_RECURSE _files RELATIVE "${_root}" "${_root}/*")
    list(SORT _files)
    set(_text "")
    foreach(_f ${_files})
        get_filename_component(_dir "${_f}" DIRECTORY)
        if(_dir)
            set(_name "${_dir}")
        elseif(_f MATCHES "\\.txt$")
            string(REGEX REPLACE "\\.txt$" "" _name "${_f}")
        else()
            set(_name "${group}")  # licenses/<component>/LICENSE
        endif()
        string(REPLACE "/" "\\" _path "LICENSES/${base}/licenses/${group}/${_f}")
        string(LENGTH "${_name}" _len)
        if(_len LESS 28)
            math(EXPR _n "28 - ${_len}")
            string(REPEAT " " ${_n} _pad)
        else()
            set(_pad "  ")
        endif()
        string(APPEND _text "    ${_name}${_pad}${_path}\n")
    endforeach()
    set(${out} "${_text}" PARENT_SCOPE)
endfunction()
file(STRINGS "${CMAKE_BINARY_DIR}/libwsireader-licenses/VERSION" _wr_ver LIMIT_COUNT 1)
file(STRINGS "${CMAKE_BINARY_DIR}/wsiannotations-licenses/VERSION" WSIANNOTATIONS_VERSION LIMIT_COUNT 1)
file(STRINGS "${CMAKE_BINARY_DIR}/wsitools-licenses/VERSION" WSITOOLS_NOTICE_VERSION LIMIT_COUNT 1)
set(LIBWSIREADER_COMPONENTS "  libwsireader ${_wr_ver}, from wsireader")
_notice_lines(libwsireader vcpkg _lines)
string(APPEND LIBWSIREADER_COMPONENTS "\n  Statically linked C libraries:\n${_lines}")
_notice_lines(libwsireader go _lines)
string(APPEND LIBWSIREADER_COMPONENTS "\n  Go runtime and modules:\n${_lines}")
# Any other group: code it derives from (opentile, tifffile; see its NOTICE).
file(GLOB _wr_groups RELATIVE "${CMAKE_BINARY_DIR}/libwsireader-licenses/licenses" "${CMAKE_BINARY_DIR}/libwsireader-licenses/licenses/*")
set(_derived "")
foreach(_g ${_wr_groups})
    if(NOT _g STREQUAL "vcpkg" AND NOT _g STREQUAL "go")
        _notice_lines(libwsireader ${_g} _lines)
        string(APPEND _derived "${_lines}")
    endif()
endforeach()
if(_derived)
    string(APPEND LIBWSIREADER_COMPONENTS "\n  Code it derives from:\n${_derived}")
endif()
string(REGEX REPLACE "\n+$" "" LIBWSIREADER_COMPONENTS "${LIBWSIREADER_COMPONENTS}")
# wsitools.exe's, the same way.
_notice_lines(wsitools vcpkg _lines)
set(WSITOOLS_COMPONENTS "  Statically linked C libraries:\n${_lines}")
_notice_lines(wsitools go _lines)
string(APPEND WSITOOLS_COMPONENTS "\n  Go runtime and modules:\n${_lines}")
string(REGEX REPLACE "\n+$" "" WSITOOLS_COMPONENTS "${WSITOOLS_COMPONENTS}")
set(VERSION "${OPENSCOPE_VERSION}")
set(QT_VERSION "${Qt6_VERSION}")
set(QT_MINOR "${Qt6_VERSION_MAJOR}.${Qt6_VERSION_MINOR}")
set(QT_MAJOR "${Qt6_VERSION_MAJOR}")
configure_file(licenses/THIRD-PARTY-NOTICES.txt "${CMAKE_BINARY_DIR}/THIRD-PARTY-NOTICES.txt" @ONLY NEWLINE_STYLE CRLF)
# ... and the LICENSES folder it refers to, as a release has it (package.sh
# copies this one), so the notices' links work in a dev build too.
set(_lic "${CMAKE_BINARY_DIR}/LICENSES")
file(REMOVE_RECURSE "${_lic}")
foreach(_pair
        "${CMAKE_CURRENT_SOURCE_DIR}/licenses/Qt-LGPL-3.0.txt|Qt-LGPL-3.0.txt"
        "${CMAKE_CURRENT_SOURCE_DIR}/licenses/Qt-GPL-3.0.txt|Qt-GPL-3.0.txt"
        "${CMAKE_CURRENT_SOURCE_DIR}/licenses/Apache-2.0.txt|Apache-2.0.txt"
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/LICENSE-FontAwesome.txt|FontAwesome-LICENSE.txt"
        "${CMAKE_BINARY_DIR}/onnxruntime-licenses/LICENSE|onnxruntime/LICENSE.txt"
        "${CMAKE_BINARY_DIR}/onnxruntime-licenses/ThirdPartyNotices.txt|onnxruntime/ThirdPartyNotices.txt"
        "${CMAKE_BINARY_DIR}/onnxruntime-licenses/PP-LCNet_x1_0_doc_ori.txt|onnxruntime/PP-LCNet_x1_0_doc_ori.txt"
        "${CMAKE_BINARY_DIR}/onnxruntime-licenses/MobileSAM.txt|onnxruntime/MobileSAM.txt"
        "${CMAKE_BINARY_DIR}/wsiannotations-licenses/clipper2-LICENSE.txt|Clipper2-LICENSE.txt"
        "${CMAKE_BINARY_DIR}/wsiannotations-licenses/LICENSE|wsiannotations/LICENSE.txt"
        "${CMAKE_BINARY_DIR}/wsiannotations-licenses/yyjson-LICENSE.txt|wsiannotations/yyjson-LICENSE.txt"
        "${CMAKE_BINARY_DIR}/wsiannotations-licenses/pugixml-LICENSE.txt|wsiannotations/pugixml-LICENSE.txt"
        "${CMAKE_BINARY_DIR}/libwsireader-licenses/LICENSE|libwsireader/LICENSE"
        "${CMAKE_BINARY_DIR}/libwsireader-licenses/NOTICE|libwsireader/NOTICE"
        "${CMAKE_BINARY_DIR}/wsitools-licenses/LICENSE|wsitools/LICENSE")
    string(REPLACE "|" ";" _p "${_pair}")
    list(GET _p 0 _from)
    list(GET _p 1 _to)
    configure_file("${_from}" "${_lic}/${_to}" COPYONLY)
endforeach()
file(COPY "${CMAKE_BINARY_DIR}/libwsireader-licenses/licenses" DESTINATION "${_lic}/libwsireader")
file(COPY "${CMAKE_BINARY_DIR}/wsitools-licenses/licenses" DESTINATION "${_lic}/wsitools")

qt_add_executable(openscope WIN32 MACOSX_BUNDLE src/main.cpp)
target_link_libraries(openscope PRIVATE openscope_core)
target_compile_definitions(openscope PRIVATE OPENSCOPE_VERSION="${OPENSCOPE_VERSION}")
if(WIN32)
    # Version resource (Properties > Details) and the icon (made from
    # resources/openscope.svg; see README). IDI_ICON1 is also the name Qt
    # looks for as the windows' default icon.
    set(_ico "${CMAKE_CURRENT_SOURCE_DIR}/resources/openscope.ico")
    set(OPENSCOPE_RC_ICON "IDI_ICON1 ICON \"${_ico}\"")
    configure_file(src/openscope.rc.in "${CMAKE_CURRENT_BINARY_DIR}/openscope.rc" @ONLY)
    target_sources(openscope PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/openscope.rc")
    # The resource compiler's input isn't scanned for files it includes.
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/openscope.rc" PROPERTIES OBJECT_DEPENDS "${_ico}")
endif()
if(APPLE)
    # OpenScope.app: wsitools beside the executable in Contents/MacOS; the
    # models, notices and licenses in Contents/Resources (apppaths::resourceDir);
    # libwsireader and ONNX Runtime in Contents/Frameworks.
    set_source_files_properties(resources/openscope.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(openscope PRIVATE resources/openscope.icns)
    set_target_properties(openscope PROPERTIES
        OUTPUT_NAME OpenScope
        MACOSX_BUNDLE_BUNDLE_NAME OpenScope
        MACOSX_BUNDLE_GUI_IDENTIFIER org.wsilabs.openscope
        MACOSX_BUNDLE_ICON_FILE openscope.icns
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${OPENSCOPE_VERSION_SHORT}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${OPENSCOPE_VERSION}"
        MACOSX_BUNDLE_COPYRIGHT "WSILabs"
        BUILD_RPATH "@executable_path/../Frameworks"
        INSTALL_RPATH "@executable_path/../Frameworks")
elseif(UNIX)
    # Linux: the libraries beside the executable in a build tree, in ../lib
    # when installed (the AppImage).
    set_target_properties(openscope PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN/../lib")
endif()
if(MSVC)
    # Keep a PDB for Release builds so crash traces have names and lines.
    target_link_options(openscope PRIVATE /DEBUG /OPT:REF /OPT:ICF)
endif()

# Tests (ctest). The tool tests need a slide: set OPENSCOPE_TEST_SLIDE.
find_package(Qt6 REQUIRED COMPONENTS Test)
enable_testing()
qt_add_executable(test_annotations tests/test_annotations.cpp)
target_link_libraries(test_annotations PRIVATE openscope_core Qt6::Test)
target_compile_definitions(test_annotations PRIVATE WSIANNOTATIONS_CORPUS="${WSIANNOTATIONS_CORPUS}")
add_test(NAME annotations COMMAND test_annotations)
# Ship the shared libraries and wsitools with the dev build (app and tests)
# so it runs as is. Windows: next to the exes, with the Qt runtime
# (windeployqt). macOS: into OpenScope.app (tests: next to them). Linux:
# next to the exes.
get_filename_component(_wr_dll_name "${LIBWSIREADER_DLL}" NAME)
if(WIN32)
    find_program(WINDEPLOYQT windeployqt HINTS "${QT6_INSTALL_PREFIX}/bin" "${Qt6_DIR}/../../../bin")
    # Both targets deploy into the same folder; build them one after the
    # other so the two windeployqt runs don't copy the same DLLs at once.
    add_dependencies(test_annotations openscope)
    foreach(_t test_annotations openscope)
        add_custom_command(TARGET ${_t} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${LIBWSIREADER_DLL}" "$<TARGET_FILE_DIR:${_t}>"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ONNXRUNTIME_DLL}" "$<TARGET_FILE_DIR:${_t}>"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${WSITOOLS_EXE}" "$<TARGET_FILE_DIR:${_t}>"
            COMMAND "${WINDEPLOYQT}" --release --no-translations --no-system-d3d-compiler --no-opengl-sw
                    --no-compiler-runtime --verbose 0 "$<TARGET_FILE:${_t}>")
    endforeach()
else()
    foreach(_t test_annotations openscope)
        set(_libdir "$<TARGET_FILE_DIR:${_t}>")
        if(APPLE AND _t STREQUAL "openscope")
            set(_libdir "$<TARGET_BUNDLE_CONTENT_DIR:openscope>/Frameworks")
        endif()
        add_custom_command(TARGET ${_t} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${_libdir}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${LIBWSIREADER_DLL}" "${_libdir}/${_wr_dll_name}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ONNXRUNTIME_DLL}" "${_libdir}/${ONNXRUNTIME_DLL_NAME}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${WSITOOLS_EXE}" "$<TARGET_FILE_DIR:${_t}>")
    endforeach()
    set_target_properties(test_annotations PROPERTIES BUILD_RPATH "$<IF:$<PLATFORM_ID:Darwin>,@executable_path,$ORIGIN>")
    if(APPLE)
        # The bundle's resources (models, notices, licenses), as package-macos.sh ships them.
        add_custom_command(TARGET openscope POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:openscope>/Resources/models"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_BINARY_DIR}/models/mobilesam_encoder.onnx"
                    "${CMAKE_BINARY_DIR}/models/mobilesam_decoder.onnx" "$<TARGET_BUNDLE_CONTENT_DIR:openscope>/Resources/models/"
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_BINARY_DIR}/LICENSES" "$<TARGET_BUNDLE_CONTENT_DIR:openscope>/Resources/LICENSES"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_BINARY_DIR}/THIRD-PARTY-NOTICES.txt" "$<TARGET_BUNDLE_CONTENT_DIR:openscope>/Resources/")
    endif()
endif()

# Smart outline's MobileSAM models (src/Sam.h): our ONNX export of MobileSAM
# (Apache-2.0) made by tools/sam_export.py, published as the release
# SAM_MODELS_RELEASE of this repo. Configure downloads them into
# <build>/models, the "models" folder beside the exe, and checks their
# SHA-256. To use other exports instead, point OPENSCOPE_SAM_MODELS at a folder
# holding mobilesam_encoder.onnx and mobilesam_decoder.onnx; they're copied
# unchecked.
set(SAM_MODELS_RELEASE "models-sam-1")
set(SAM_ENCODER_SHA256 "b2fea55a5a237ee04c6ecffb629990d9281cb88e682b3bdce0c86a02c94ca51c")
set(SAM_DECODER_SHA256 "a4b1a2c6b388ac99a6a9f2ddb30fe2a9fa8e461a386d94b410937201c6636f9e")
set(OPENSCOPE_SAM_MODELS "" CACHE PATH "Folder with MobileSAM ONNX models to use instead of the released ones")
foreach(_part encoder decoder)
    set(_f "mobilesam_${_part}.onnx")
    string(TOUPPER "${_part}" _p)
    set(_dst "${CMAKE_BINARY_DIR}/models/${_f}")
    if(OPENSCOPE_SAM_MODELS)
        if(NOT EXISTS "${OPENSCOPE_SAM_MODELS}/${_f}")
            message(FATAL_ERROR "Smart outline: no ${_f} in OPENSCOPE_SAM_MODELS (${OPENSCOPE_SAM_MODELS})")
        endif()
        configure_file("${OPENSCOPE_SAM_MODELS}/${_f}" "${_dst}" COPYONLY)
        continue()
    endif()
    if(EXISTS "${_dst}")
        file(SHA256 "${_dst}" _have)
        if(_have STREQUAL "${SAM_${_p}_SHA256}")
            continue()
        endif()
    endif()
    message(STATUS "Smart outline: downloading ${_f} (${SAM_MODELS_RELEASE})")
    file(DOWNLOAD
        "https://github.com/WSILabs/openscope/releases/download/${SAM_MODELS_RELEASE}/${_f}"
        "${_dst}"
        EXPECTED_HASH "SHA256=${SAM_${_p}_SHA256}"
        STATUS _st)
    list(GET _st 0 _code)
    if(NOT _code EQUAL 0)
        file(REMOVE "${_dst}")
        message(FATAL_ERROR "Smart outline: ${_f} download failed: ${_st}")
    endif()
endforeach()

# MobileSAM spike (not shipped): click-to-outline timing and quality.
option(OPENSCOPE_SAM_SPIKE "Build tools/sam_spike (MobileSAM spike)" OFF)
if(OPENSCOPE_SAM_SPIKE)
    qt_add_executable(sam_spike tools/sam_spike.cpp)
    target_link_libraries(sam_spike PRIVATE openscope_core)
    add_dependencies(sam_spike test_annotations)
endif()
