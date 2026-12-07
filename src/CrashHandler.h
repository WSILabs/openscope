#pragma once

#include <string>

// Prints a symbolized stack trace on an unhandled exception (Windows).
void installCrashHandler();
// A folder to try first for openscope-crash.txt (before the exe's and %TEMP%).
void setCrashLogDir(const std::wstring& dir);
