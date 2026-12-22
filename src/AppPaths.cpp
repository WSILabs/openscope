#include "AppPaths.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QProcess>
#include <QTemporaryFile>
#include <QUrl>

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

QString resourceDir() {
    const QDir exe(QCoreApplication::applicationDirPath());
#if defined(Q_OS_MACOS)
    const QString bundled = exe.filePath(QStringLiteral("../Resources"));
    if (QFileInfo(bundled + QStringLiteral("/THIRD-PARTY-NOTICES.txt")).exists()) return QDir::cleanPath(bundled);
#elif !defined(Q_OS_WIN)
    const QString shared = exe.filePath(QStringLiteral("../share/openscope"));
    if (QFileInfo(shared).isDir()) return QDir::cleanPath(shared);
#endif
    return exe.path();
}

QString helperPath(const QString& name) {
#ifdef Q_OS_WIN
    const QString file = name + QStringLiteral(".exe");
#else
    const QString file = name;
#endif
    const QString p = QDir(QCoreApplication::applicationDirPath()).filePath(file);
    return QFileInfo::exists(p) ? p : QString();
}

void showInFileManager(const QString& path) {
    const QFileInfo fi(path);
#if defined(Q_OS_WIN)
    QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), QDir::toNativeSeparators(fi.absoluteFilePath())});
#elif defined(Q_OS_MACOS)
    QProcess::startDetached(QStringLiteral("open"), {QStringLiteral("-R"), fi.absoluteFilePath()});
#else
    // No common way to select a file: open its folder.
    QDesktopServices::openUrl(QUrl::fromLocalFile(fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath()));
#endif
}

}  // namespace apppaths
