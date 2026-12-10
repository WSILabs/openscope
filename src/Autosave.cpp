#include "Autosave.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <algorithm>

#include "Annotations.h"
#include "AppPaths.h"

namespace autosave {

QString slideKey(const QString& slidePath) {
    const QFileInfo fi(slidePath);
    QCryptographicHash h(QCryptographicHash::Sha1);
    if (fi.isDir()) {
        QStringList entries;
        QDirIterator it(slidePath, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            entries << QStringLiteral("%1:%2").arg(QDir(slidePath).relativeFilePath(it.filePath())).arg(it.fileInfo().size());
        }
        if (entries.isEmpty()) return {};
        std::sort(entries.begin(), entries.end());
        h.addData(entries.join(QLatin1Char('\n')).toUtf8());
    } else {
        QFile f(slidePath);
        if (!f.open(QIODevice::ReadOnly)) return {};
        constexpr qint64 kChunk = 1 << 20;
        const qint64 size = f.size();
        h.addData(QByteArray::number(size));
        h.addData(f.read(kChunk));
        if (size > 2 * kChunk) {
            f.seek(size - kChunk);
            h.addData(f.read(kChunk));
        }
    }
    return QString::fromLatin1(h.result().toHex().left(24));
}

QString folder() {
    return QDir(apppaths::appDataDir()).filePath(QStringLiteral("annotations"));
}

QString fileFor(const QString& key) {
    return key.isEmpty() ? QString() : QDir(folder()).filePath(key + QStringLiteral(".json"));
}

QString savedFile(const QString& key) {
    const QString path = fileFor(key);
    if (path.isEmpty()) return {};
    if (QFileInfo::exists(path)) return path;
    if (!apppaths::portable()) return {};
    // Saved before the app went portable.
    const QString user = QDir(apppaths::userAppDataDir()).filePath(QStringLiteral("annotations/%1.json").arg(key));
    return QFileInfo::exists(user) ? user : QString();
}

int savedCount(const QString& key) {
    const QString path = savedFile(key);
    if (path.isEmpty()) return -1;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return -1;
    const QJsonObject doc = QJsonDocument::fromJson(f.readAll()).object();
    int n = 0;
    for (const QJsonValue& l : doc.value(QLatin1String("layers")).toArray())
        n += int(l.toObject().value(QLatin1String("features")).toObject().value(QLatin1String("features")).toArray().size());
    return n;
}

bool save(const AnnotationModel& m, const QString& key, const QString& slidePath, QString* error) {
    const QString path = fileFor(key);
    if (path.isEmpty()) {
        if (error) *error = QStringLiteral("can't read the slide to identify it");
        return false;
    }
    if (!m.featureCount() && m.classes().empty()) {
        QFile::remove(path);
        return true;
    }
    if (!QDir().mkpath(folder())) {
        if (error) *error = QStringLiteral("can't create %1").arg(QDir::toNativeSeparators(folder()));
        return false;
    }
    QJsonObject doc = m.layersJson();
    doc[QStringLiteral("openscope")] = QJsonObject{
        {QStringLiteral("version"), 1},
        {QStringLiteral("slide"), QFileInfo(slidePath).absoluteFilePath()},
        {QStringLiteral("saved"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
    };
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    f.write(QJsonDocument(doc).toJson(QJsonDocument::Compact));
    if (!f.commit()) {
        if (error) *error = f.errorString();
        return false;
    }
    return true;
}

bool restore(AnnotationModel& m, const QString& key, QString* error) {
    const QString path = savedFile(key);
    if (path.isEmpty()) return false;
    return m.importFile(path, error);
}

}  // namespace autosave
