// Where the app keeps its settings and data.
//
// Portable mode: when a writable folder named `data` sits next to the exe
// (the release zip ships one), settings go to data\WSILabs\OpenScope.ini and
// annotation autosaves to data\annotations\, so everything travels with the
// folder and deleting it leaves nothing behind. Otherwise the usual per-user
// places: the registry (HKCU\Software\WSILabs\OpenScope) and
// %LOCALAPPDATA%\WSILabs\OpenScope.
#pragma once

#include <QString>

namespace apppaths {

// Decides the mode and points QSettings at the ini file in portable mode
// (copying the registry's settings into it on first use). Call once, after
// the QApplication and its organization and application names exist.
// `appDir` is the exe's folder (the tests pass another).
void init(const QString& appDir = {});

bool portable();
// The `data` folder in portable mode; empty otherwise.
QString dataDir();
// The folder for app data such as autosaves: dataDir() in portable mode,
// else the per-user app data folder.
QString appDataDir();
// The per-user app data folder, also in portable mode (to find autosaves
// written before the app went portable).
QString userAppDataDir();

}  // namespace apppaths
