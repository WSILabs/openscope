@echo off
rem Configure and build openscope-qt with MSVC + Ninja (CMakePresets.json).
rem   build.cmd           Release build in build\
rem   build.cmd debug     Debug build in build-debug\
rem QT_DIR: the Qt msvc2022_64 kit (required; set it once as a user environment
rem variable). Visual Studio is found with vswhere; set VS_DIR to pick one.
rem libwsireader is downloaded (the release pinned in cmake/libwsireader.cmake).
setlocal
set "PRESET=%~1"
if "%PRESET%"=="" set "PRESET=release"

if "%QT_DIR%"=="" goto :noqt
if not exist "%QT_DIR%\lib\cmake\Qt6\Qt6Config.cmake" goto :badqt

rem Already in a Visual Studio developer environment: use it.
if defined VSCMD_VER goto :build

if defined VS_DIR goto :vcvars
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :novs
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS_DIR=%%i"
if not defined VS_DIR goto :novs

:vcvars
rem vcvars64.bat runs vswhere itself and expects it on PATH.
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
if not exist "%VS_DIR%\VC\Auxiliary\Build\vcvars64.bat" goto :novs
call "%VS_DIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

:build
cd /d "%~dp0" || exit /b 1
cmake --preset %PRESET% || exit /b 1
cmake --build --preset %PRESET% || exit /b 1
exit /b 0

:noqt
echo build.cmd: set QT_DIR to your Qt msvc2022_64 kit, e.g.
echo   setx QT_DIR C:\path\to\Qt\6.10.3\msvc2022_64
exit /b 1

:badqt
echo build.cmd: QT_DIR=%QT_DIR% is not a Qt 6 kit (no lib\cmake\Qt6\Qt6Config.cmake)
exit /b 1

:novs
echo build.cmd: no Visual Studio with the C++ x64 tools found (vswhere, or VS_DIR=%VS_DIR%)
exit /b 1
