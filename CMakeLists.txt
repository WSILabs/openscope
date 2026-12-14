cmake_minimum_required(VERSION 3.21)
project(openscope_qt VERSION 0.0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# QRhi (Qt's GPU abstraction) is semi-public: its headers come with GuiPrivate,
# and its API may change between Qt minor versions.
find_package(Qt6 6.7 REQUIRED COMPONENTS Core Gui GuiPrivate Widgets Svg ShaderTools)
qt_standard_project_setup()

# libwsireader (wsireader's C API): the pinned release, downloaded.
include(cmake/libwsireader.cmake)

# wsi-annotations: annotation file I/O, and Clipper2 3.0.0 (Boost license),
# the polygon booleans and offsetting our geometry code uses too.
include(cmake/wsiannotations.cmake)

# ONNX Runtime and the label orientation model (see the file).
include(cmake/onnxruntime.cmake)

# Everything but main() goes in a static library shared with the tests.
qt_add_library(openscope_core STATIC
    src/Annotations.cpp src/Annotations.h
    src/AnnotationIO.cpp src/AnnotationIO.h
    src/AnnotationTools.cpp src/AnnotationTools.h
    src/AppPaths.cpp src/AppPaths.h
    src/Autosave.cpp src/Autosave.h
    src/ViewRotation.h
    src/DisplayCache.cpp src/DisplayCache.h
    src/Geometry.cpp src/Geometry.h
    src/PropertiesPanel.cpp src/PropertiesPanel.h
    src/SelectEdit.cpp src/SelectEdit.h
    src/AreaEdit.cpp src/AreaEdit.h
    src/Operations.cpp src/Operations.h
    src/LayerClassPanels.cpp src/LayerClassPanels.h
    src/Bench.cpp src/Bench.h
    src/CrashHandler.cpp src/CrashHandler.h
    src/Icons.cpp src/Icons.h
    src/LabelOrientation.cpp src/LabelOrientation.h
    src/MainWindow.cpp src/MainWindow.h
    src/Sam.cpp src/Sam.h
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
qt_add_shaders(openscope_core "shaders"
    PREFIX "/shaders"
    FILES shaders/tile.vert shaders/tile.frag
)
# Toolbar icons: Font Awesome Free 7.3.1 SVGs (CC BY 4.0), as in wsi-viewer.
file(GLOB ICON_FILES RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" resources/icons/*.svg)
qt_add_resources(openscope_core "icons"
    PREFIX "/icons"
    BASE "resources/icons"
    FILES ${ICON_FILES}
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
    target_link_libraries(openscope_core PUBLIC dbghelp)
endif()

# The release version (CI passes the tag's, e.g. 0.1.0 or 0.1.0-rc1): shown in
# About and --version, and in the exe's version resource.
set(OPENSCOPE_VERSION "${PROJECT_VERSION}" CACHE STRING "Version shown in the app and the exe's properties")
if(NOT OPENSCOPE_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)")
    message(FATAL_ERROR "OPENSCOPE_VERSION=${OPENSCOPE_VERSION} doesn't start with major.minor.patch")
endif()
set(OPENSCOPE_VERSION_NUMERIC "${CMAKE_MATCH_1},${CMAKE_MATCH_2},${CMAKE_MATCH_3},0")

qt_add_executable(openscope-qt WIN32 src/main.cpp)
target_link_libraries(openscope-qt PRIVATE openscope_core)
target_compile_definitions(openscope-qt PRIVATE OPENSCOPE_VERSION="${OPENSCOPE_VERSION}")
if(WIN32)
    # Version resource (Properties > Details) and the icon (made from
    # resources/openscope.svg; see README). IDI_ICON1 is also the name Qt
    # looks for as the windows' default icon.
    set(_ico "${CMAKE_CURRENT_SOURCE_DIR}/resources/openscope.ico")
    set(OPENSCOPE_RC_ICON "IDI_ICON1 ICON \"${_ico}\"")
    configure_file(src/openscope.rc.in "${CMAKE_CURRENT_BINARY_DIR}/openscope.rc" @ONLY)
    target_sources(openscope-qt PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/openscope.rc")
    # The resource compiler's input isn't scanned for files it includes.
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/openscope.rc" PROPERTIES OBJECT_DEPENDS "${_ico}")
endif()
if(MSVC)
    # Keep a PDB for Release builds so crash traces have names and lines.
    target_link_options(openscope-qt PRIVATE /DEBUG /OPT:REF /OPT:ICF)
endif()

# Tests (ctest). The tool tests need a slide: set OPENSCOPE_TEST_SLIDE.
find_package(Qt6 REQUIRED COMPONENTS Test)
enable_testing()
qt_add_executable(test_annotations tests/test_annotations.cpp)
target_link_libraries(test_annotations PRIVATE openscope_core Qt6::Test)
target_compile_definitions(test_annotations PRIVATE WSIANNOTATIONS_CORPUS="${WSIANNOTATIONS_CORPUS}")
add_test(NAME annotations COMMAND test_annotations)
# Copy libwsireader.dll and the Qt runtime (DLLs + platform plugin) next to the
# exes so the dev build (app and tests) runs without Qt on PATH.
find_program(WINDEPLOYQT windeployqt HINTS "${QT6_INSTALL_PREFIX}/bin" "${Qt6_DIR}/../../../bin")
# Both targets deploy into the same folder; build them one after the other so
# the two windeployqt runs don't copy the same DLLs at once.
add_dependencies(test_annotations openscope-qt)
add_custom_command(TARGET test_annotations POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${LIBWSIREADER_DLL}" "$<TARGET_FILE_DIR:test_annotations>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ONNXRUNTIME_DLL}" "$<TARGET_FILE_DIR:test_annotations>"
    COMMAND "${WINDEPLOYQT}" --release --no-translations --no-system-d3d-compiler --no-opengl-sw
            --no-compiler-runtime --verbose 0 "$<TARGET_FILE:test_annotations>")
add_custom_command(TARGET openscope-qt POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${LIBWSIREADER_DLL}" "$<TARGET_FILE_DIR:openscope-qt>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ONNXRUNTIME_DLL}" "$<TARGET_FILE_DIR:openscope-qt>"
    COMMAND "${WINDEPLOYQT}" --release --no-translations --no-system-d3d-compiler --no-opengl-sw
            --no-compiler-runtime --verbose 0 "$<TARGET_FILE:openscope-qt>")

# Smart outline's MobileSAM models (src/Sam.h), made by tools/sam_export.py.
# Not downloaded yet: point OPENSCOPE_SAM_MODELS at a folder holding
# mobilesam_encoder.onnx and mobilesam_decoder.onnx (default: models/sam in
# the source tree, which git ignores). They're copied to <build>/models, the
# "models" folder beside the exe; without them the tool says it can't run.
set(OPENSCOPE_SAM_MODELS "${CMAKE_CURRENT_SOURCE_DIR}/models/sam" CACHE PATH "Folder with the MobileSAM ONNX models")
foreach(_f mobilesam_encoder.onnx mobilesam_decoder.onnx)
    if(EXISTS "${OPENSCOPE_SAM_MODELS}/${_f}")
        configure_file("${OPENSCOPE_SAM_MODELS}/${_f}" "${CMAKE_BINARY_DIR}/models/${_f}" COPYONLY)
    else()
        message(STATUS "Smart outline: no ${_f} in ${OPENSCOPE_SAM_MODELS}; the tool won't run")
    endif()
endforeach()

# MobileSAM spike (not shipped): click-to-outline timing and quality.
option(OPENSCOPE_SAM_SPIKE "Build tools/sam_spike (MobileSAM spike)" OFF)
if(OPENSCOPE_SAM_SPIKE)
    qt_add_executable(sam_spike tools/sam_spike.cpp)
    target_link_libraries(sam_spike PRIVATE openscope_core)
    add_dependencies(sam_spike test_annotations)
endif()
