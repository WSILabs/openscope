#include "AppPaths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryFile>

namespace apppaths {

namespace {

QString g_dataDir;

// Whether files can be created in `dir` (QFileInfo::isWritable doesn't
// reflect Windows ACLs, e.g. a folder under Program Files).
bool canWriteIn(const QString& dir) {
    QTemporaryFile probe(QDir(dir).filePath(QStringLiteral("write-test-XXXXXX")));
    return probe.open();
}

}  // namespace

void init(const QString& appDir) {
    g_dataDir.clear();
    const QString dir = appDir.isEmpty() ? QCoreApplication::applicationDirPath() : appDir;
    const QString data = QDir(dir).filePath(QStringLiteral("data"));
    if (!QFileInfo(data).isDir() || !canWriteIn(data)) return;
    g_dataDir = QDir::cleanPath(data);

    // Both scopes, so nothing is read from outside the folder either.
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, g_dataDir);
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, g_dataDir);

    // First portable start: carry over the settings this user already has.
    QSettings ini;
    if (QFileInfo::exists(ini.fileName())) return;
    const QSettings native(QSettings::NativeFormat, QSettings::UserScope, QCoreApplication::organizationName(),
                           QCoreApplication::applicationName());
    const QStringList keys = native.allKeys();
    for (const QString& k : keys) ini.setValue(k, native.value(k));
    ini.sync();
}

bool portable() { return !g_dataDir.isEmpty(); }

QString dataDir() { return g_dataDir; }

QString userAppDataDir() { return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation); }

QString appDataDir() { return portable() ? g_dataDir : userAppDataDir(); }

}  // namespace apppaths
