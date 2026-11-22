cmake_minimum_required(VERSION 3.21)
project(openscope_qt VERSION 0.0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# QRhi (Qt's GPU abstraction) is semi-public: its headers come with GuiPrivate,
# and its API may change between Qt minor versions.
find_package(Qt6 6.7 REQUIRED COMPONENTS Core Gui GuiPrivate Widgets Svg ShaderTools)
qt_standard_project_setup()

# libopentile: opentile-go + codecs + lcms2 as a self-contained DLL with a C
# API (WSILabs/openscope-native, libopentile/build-dll.sh). Point this at the
# directory holding opentile.h, libopentile.lib and libopentile.dll.
set(LIBOPENTILE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../openscope-native/libopentile" CACHE PATH "libopentile directory")
add_library(opentile SHARED IMPORTED)
set_target_properties(opentile PROPERTIES
    IMPORTED_IMPLIB "${LIBOPENTILE_DIR}/libopentile.lib"
    IMPORTED_LOCATION "${LIBOPENTILE_DIR}/libopentile.dll"
    INTERFACE_INCLUDE_DIRECTORIES "${LIBOPENTILE_DIR}")

# Clipper2 2.0.1 (Boost license): polygon booleans and offsetting.
add_library(clipper2 STATIC
    third_party/clipper2/src/clipper.engine.cpp
    third_party/clipper2/src/clipper.offset.cpp
    third_party/clipper2/src/clipper.rectclip.cpp
)
target_include_directories(clipper2 PUBLIC third_party/clipper2/include)
if(MSVC)
    target_compile_options(clipper2 PRIVATE /W1 /utf-8)
endif()

# Everything but main() goes in a static library shared with the tests.
qt_add_library(openscope_core STATIC
    src/Annotations.cpp src/Annotations.h
    src/AnnotationTools.cpp src/AnnotationTools.h
    src/Autosave.cpp src/Autosave.h
    src/Geometry.cpp src/Geometry.h
    src/PropertiesPanel.cpp src/PropertiesPanel.h
    src/SelectEdit.cpp src/SelectEdit.h
    src/AreaEdit.cpp src/AreaEdit.h
    src/Operations.cpp src/Operations.h
    src/LayerClassPanels.cpp src/LayerClassPanels.h
    src/Bench.cpp src/Bench.h
    src/CrashHandler.cpp src/CrashHandler.h
    src/Icons.cpp src/Icons.h
    src/MainWindow.cpp src/MainWindow.h
    src/Slide.cpp src/Slide.h
    src/SlideLayerPainter.cpp src/SlideLayerPainter.h
    src/SlideView.cpp src/SlideView.h
    src/TileLoader.cpp src/TileLoader.h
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
target_link_libraries(openscope_core PUBLIC Qt6::Widgets Qt6::Gui Qt6::GuiPrivate Qt6::Svg opentile clipper2)

if(MSVC)
    target_compile_options(openscope_core PUBLIC /W4 /permissive- /utf-8 /Zi)
    target_link_libraries(openscope_core PUBLIC dbghelp)
endif()

qt_add_executable(openscope-qt WIN32 src/main.cpp)
target_link_libraries(openscope-qt PRIVATE openscope_core)
if(MSVC)
    # Keep a PDB for Release builds so crash traces have names and lines.
    target_link_options(openscope-qt PRIVATE /DEBUG /OPT:REF /OPT:ICF)
endif()

# Tests (ctest). The tool tests need a slide: set OPENSCOPE_TEST_SLIDE.
find_package(Qt6 REQUIRED COMPONENTS Test)
enable_testing()
qt_add_executable(test_annotations tests/test_annotations.cpp)
target_link_libraries(test_annotations PRIVATE openscope_core Qt6::Test)
add_test(NAME annotations COMMAND test_annotations)
# Copy libopentile.dll and the Qt runtime (DLLs + platform plugin) next to the
# exes so the dev build (app and tests) runs without Qt on PATH.
find_program(WINDEPLOYQT windeployqt HINTS "${QT6_INSTALL_PREFIX}/bin" "${Qt6_DIR}/../../../bin")
# Both targets deploy into the same folder; build them one after the other so
# the two windeployqt runs don't copy the same DLLs at once.
add_dependencies(test_annotations openscope-qt)
add_custom_command(TARGET test_annotations POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${LIBOPENTILE_DIR}/libopentile.dll" "$<TARGET_FILE_DIR:test_annotations>"
    COMMAND "${WINDEPLOYQT}" --release --no-translations --no-system-d3d-compiler --no-opengl-sw
            --no-compiler-runtime --verbose 0 "$<TARGET_FILE:test_annotations>")
add_custom_command(TARGET openscope-qt POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${LIBOPENTILE_DIR}/libopentile.dll" "$<TARGET_FILE_DIR:openscope-qt>"
    COMMAND "${WINDEPLOYQT}" --release --no-translations --no-system-d3d-compiler --no-opengl-sw
            --no-compiler-runtime --verbose 0 "$<TARGET_FILE:openscope-qt>")
