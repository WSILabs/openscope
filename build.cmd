@echo off
rem Configure and build openscope-qt (Release) with MSVC + Ninja.
rem QT_DIR: the Qt msvc2022_64 kit (required); LIBOPENTILE_DIR defaults to ../openscope-native/libopentile.
if "%QT_DIR%"=="" (
    echo build.cmd: set QT_DIR to your Qt msvc2022_64 kit, e.g.
    echo   set QT_DIR=C:\path\to\Qt\6.10.3\msvc2022_64
    exit /b 1
)
if not exist "%QT_DIR%\lib\cmake\Qt6\Qt6Config.cmake" (
    echo build.cmd: QT_DIR=%QT_DIR% is not a Qt 6 kit ^(no lib\cmake\Qt6\Qt6Config.cmake^)
    exit /b 1
)
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cmake -S "%~dp0." -B "%~dp0build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="%QT_DIR%" || exit /b 1
cmake --build "%~dp0build" || exit /b 1
