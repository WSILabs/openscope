cmake_minimum_required(VERSION 3.21)
project(openscope_qt VERSION 0.0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# QRhi (Qt's GPU abstraction) is semi-public: its headers come with GuiPrivate,
# and its API may change between Qt minor versions.
find_package(Qt6 6.7 REQUIRED COMPONENTS Core Gui GuiPrivate Widgets ShaderTools)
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

qt_add_executable(openscope-qt WIN32
    src/main.cpp
    src/MainWindow.cpp src/MainWindow.h
    src/Slide.cpp src/Slide.h
    src/TileLoader.cpp src/TileLoader.h
    src/SlideView.cpp src/SlideView.h
    src/Navigator.cpp src/Navigator.h
    src/Bench.cpp src/Bench.h
    src/CrashHandler.cpp src/CrashHandler.h
)

qt_add_shaders(openscope-qt "shaders"
    PREFIX "/shaders"
    FILES shaders/tile.vert shaders/tile.frag
)

target_link_libraries(openscope-qt PRIVATE Qt6::Widgets Qt6::Gui Qt6::GuiPrivate opentile)
if(MSVC)
    target_compile_options(openscope-qt PRIVATE /W4 /permissive- /utf-8 /Zi)
    # Keep a PDB for Release builds so crash traces have names and lines.
    target_link_options(openscope-qt PRIVATE /DEBUG /OPT:REF /OPT:ICF)
    target_link_libraries(openscope-qt PRIVATE dbghelp)
endif()

# Copy libopentile.dll next to the exe.
add_custom_command(TARGET openscope-qt POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${LIBOPENTILE_DIR}/libopentile.dll" "$<TARGET_FILE_DIR:openscope-qt>")
