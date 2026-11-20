@echo off
rem Configure and build openscope-qt (Release) with MSVC + Ninja.
rem QT_DIR: the Qt msvc2022_64 kit; LIBOPENTILE_DIR defaults to ../openscope-native/libopentile.
if "%QT_DIR%"=="" set QT_DIR=C:\Users\Cornish\tools\Qt\6.10.3\msvc2022_64
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cmake -S "%~dp0." -B "%~dp0build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="%QT_DIR%" || exit /b 1
cmake --build "%~dp0build" || exit /b 1
