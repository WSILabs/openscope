#include "Extract.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLocale>

#include <algorithm>
#include <cmath>

#include "AppPaths.h"
#include "Annotations.h"
#include "Geometry.h"

namespace extract {

QString toolPath() {
    return apppaths::helperPath(QStringLiteral("wsitools"));
}

// ---- capabilities and info ---------------------------------------------------

const Container* Capabilities::find(const QString& name) const {
    for (const Container& c : containers)
        if (c.name == name) return &c;
    return nullptr;
}

namespace {
QStringList strings(const QJsonValue& v) {
    QStringList out;
    for (const QJsonValue& s : v.toArray()) out << s.toString();
    return out;
}

bool parseObject(const QByteArray& json, QJsonObject* out, QString* error) {
    QJsonParseError pe;
    const QJsonDocument d = QJsonDocument::fromJson(json, &pe);
    if (!d.isObject()) {
        if (error) *error = QCoreApplication::translate("extract", "wsitools gave no readable answer (%1)").arg(pe.errorString());
        return false;
    }
    *out = d.object();
    return true;
}

// The order the dialog lists targets in: the common ones first.
int containerRank(const QString& name) {
    static const QStringList order = {QStringLiteral("svs"), QStringLiteral("tiff"), QStringLiteral("ome-tiff"),
                                      QStringLiteral("cog-wsi"), QStringLiteral("dicom"), QStringLiteral("dzi"),
                                      QStringLiteral("szi"), QStringLiteral("bif"), QStringLiteral("ife")};
    const qsizetype i = order.indexOf(name);
    return i < 0 ? int(order.size()) : int(i);
}
}  // namespace

bool parseCapabilities(const QByteArray& json, Capabilities* out, QString* error) {
    QJsonObject o;
    if (!parseObject(json, &o, error)) return false;
    if (o.value(QLatin1String("schema")).toInt() != 1) {
        if (error) *error = QCoreApplication::translate("extract", "wsitools' capabilities have a schema this version doesn't know");
        return false;
    }
    Capabilities c;
    c.version = o.value(QLatin1String("version")).toString();
    c.commands = strings(o.value(QLatin1String("commands")));
    c.iccApply = o.value(QLatin1String("icc_apply")).toBool();
    const QJsonObject codecs = o.value(QLatin1String("codecs")).toObject();
    for (auto it = codecs.begin(); it != codecs.end(); ++it)
        if (it.value().toObject().value(QLatin1String("encode")).toBool()) c.encoders << it.key();
    const QJsonObject containers = o.value(QLatin1String("containers")).toObject();
    for (auto it = containers.begin(); it != containers.end(); ++it) {
        const QJsonObject co = it.value().toObject();
        Container k;
        k.name = it.key();
        for (const QString& codec : strings(co.value(QLatin1String("codecs")).toObject().value(QLatin1String("conformant"))))
            if (c.encoders.contains(codec)) k.codecs << codec;
        const QJsonObject crop = co.value(QLatin1String("lossless_crop")).toObject();
        k.losslessFrom = strings(crop.value(QLatin1String("source_codecs")));
        k.losslessTileSize = crop.value(QLatin1String("tile_size")).toInt();
        k.fixedTileSize = co.value(QLatin1String("tile_size")).toInt();
        // wsitools doesn't list it yet (it refuses any other --tile-size).
        if (!k.fixedTileSize && k.name == QLatin1String("ife")) k.fixedTileSize = 256;
        k.dropAssociated = strings(co.value(QLatin1String("drop_associated")));
        k.description = co.value(QLatin1String("description")).toBool();
        if (!k.codecs.isEmpty()) c.containers.push_back(std::move(k));
    }
    std::stable_sort(c.containers.begin(), c.containers.end(),
                     [](const Container& a, const Container& b) { return containerRank(a.name) < containerRank(b.name); });
    *out = std::move(c);
    return true;
}

bool parseInfo(const QByteArray& json, SourceInfo* out, QString* error) {
    QJsonObject o;
    if (!parseObject(json, &o, error)) return false;
    SourceInfo s;
    s.format = o.value(QLatin1String("format")).toString();
    const QJsonArray levels = o.value(QLatin1String("levels")).toArray();
    if (!levels.isEmpty()) {
        const QJsonObject l0 = levels[0].toObject();
        s.codec = l0.value(QLatin1String("compression")).toString();
        s.tile = QSize(l0.value(QLatin1String("tile_width")).toInt(), l0.value(QLatin1String("tile_height")).toInt());
    }
    s.iccBytes = qint64(o.value(QLatin1String("metadata")).toObject().value(QLatin1String("icc_profile_bytes")).toDouble());
    for (const QJsonValue& v : o.value(QLatin1String("associated_images")).toArray()) {
        const QJsonObject a = v.toObject();
        const QString type = a.value(QLatin1String("type")).toString();
        if (type.isEmpty()) continue;
        s.associated.push_back({type, QSize(a.value(QLatin1String("width")).toInt(), a.value(QLatin1String("height")).toInt())});
    }
    *out = s;
    return true;
}

QString associatedLabel(const QString& type) {
    if (type == QLatin1String("thumbnail")) return QCoreApplication::translate("extract", "Thumbnail");
    if (type == QLatin1String("label")) return QCoreApplication::translate("extract", "Label");
    // wsitools' "overview" is what Aperio and ImageScope call the macro.
    if (type == QLatin1String("overview") || type == QLatin1String("macro")) return QCoreApplication::translate("extract", "Macro");
    if (type == QLatin1String("map")) return QCoreApplication::translate("extract", "Map");
    if (type == QLatin1String("probability")) return QCoreApplication::translate("extract", "Probability map");
    return type;
}

QString sameFormatTarget(const QString& f) {
    if (f == QLatin1String("generic-tiff")) return QStringLiteral("tiff");
    static const QStringList same = {QStringLiteral("svs"), QStringLiteral("ome-tiff"), QStringLiteral("cog-wsi"),
                                     QStringLiteral("dicom"), QStringLiteral("bif"), QStringLiteral("ife")};
    return same.contains(f) ? f : QString();
}

bool isFlat(const QString& container) { return container.startsWith(QLatin1String("flat-")); }

QStringList flatFormats() { return {QStringLiteral("flat-jpeg"), QStringLiteral("flat-png"), QStringLiteral("flat-tiff")}; }

bool tileFits(const QString& container, QSize tile) {
    static const QStringList tiff = {QStringLiteral("svs"), QStringLiteral("tiff"), QStringLiteral("ome-tiff"), QStringLiteral("cog-wsi"),
                                     QStringLiteral("bif")};
    if (!tiff.contains(container) || tile.isEmpty()) return true;
    return tile.width() % 16 == 0 && tile.height() % 16 == 0;
}

bool hasDryRun(const Job& j) {
    if (isFlat(j.container)) return false;
    if (j.wholeSlide && j.lossless && j.factor == 1) {
        // A plain convert: reported for these.
        static const QStringList plain = {QStringLiteral("svs"), QStringLiteral("tiff"), QStringLiteral("ome-tiff"), QStringLiteral("cog-wsi"),
                                          QStringLiteral("dicom")};
        return plain.contains(j.container);
    }
    if (j.container == QLatin1String("dzi") || j.container == QLatin1String("szi")) return false;
    if (j.container == QLatin1String("ife")) return j.lossless && j.factor == 1;
    return true;
}

bool descriptionFits(const QString& container, const QString& text) {
    static const QStringList ascii = {QStringLiteral("svs"), QStringLiteral("tiff"), QStringLiteral("cog-wsi")};
    if (!ascii.contains(container)) return true;
    return std::all_of(text.begin(), text.end(), [](QChar c) { return c.unicode() >= 0x20 && c.unicode() < 0x7f; });
}

QString containerLabel(const QString& name) {
    if (name == QLatin1String("flat-jpeg")) return QCoreApplication::translate("extract", "JPEG image");
    if (name == QLatin1String("flat-png")) return QCoreApplication::translate("extract", "PNG image");
    if (name == QLatin1String("flat-tiff")) return QCoreApplication::translate("extract", "TIFF image (flat)");
    if (name == QLatin1String("svs")) return QStringLiteral("SVS (Aperio)");
    if (name == QLatin1String("tiff")) return QStringLiteral("TIFF");
    if (name == QLatin1String("ome-tiff")) return QStringLiteral("OME-TIFF");
    if (name == QLatin1String("cog-wsi")) return QStringLiteral("COG-WSI");
    if (name == QLatin1String("dicom")) return QStringLiteral("DICOM (a folder)");
    if (name == QLatin1String("dzi")) return QStringLiteral("Deep Zoom (DZI)");
    if (name == QLatin1String("szi")) return QStringLiteral("Deep Zoom, zipped (SZI)");
    if (name == QLatin1String("bif")) return QStringLiteral("BIF (Ventana)");
    if (name == QLatin1String("ife")) return QStringLiteral("Iris (IFE)");
    return name;
}

QString containerSuffix(const QString& name) {
    if (name == QLatin1String("svs")) return QStringLiteral(".svs");
    if (name == QLatin1String("tiff")) return QStringLiteral(".tif");
    if (name == QLatin1String("ome-tiff")) return QStringLiteral(".ome.tif");
    if (name == QLatin1String("cog-wsi")) return QStringLiteral(".tiff");
    if (name == QLatin1String("dicom")) return QString();
    if (name == QLatin1String("dzi")) return QStringLiteral(".dzi");
    if (name == QLatin1String("szi")) return QStringLiteral(".szi");
    if (name == QLatin1String("bif")) return QStringLiteral(".bif");
    if (name == QLatin1String("ife")) return QStringLiteral(".iris");
    if (name == QLatin1String("flat-jpeg")) return QStringLiteral(".jpg");
    if (name == QLatin1String("flat-png")) return QStringLiteral(".png");
    if (name == QLatin1String("flat-tiff")) return QStringLiteral(".tif");
    return QStringLiteral(".") + name;
}

namespace {
// The file name without its slide ending (".ome.tif" counts as one).
QString stemOf(const QString& fileName) {
    for (const char* two : {".ome.tif", ".ome.tiff"})
        if (fileName.endsWith(QLatin1String(two), Qt::CaseInsensitive)) return fileName.left(fileName.size() - qsizetype(strlen(two)));
    const qsizetype dot = fileName.lastIndexOf(QLatin1Char('.'));
    return dot > 0 ? fileName.left(dot) : fileName;
}
}  // namespace

QString withSuffix(const QString& path, const QString& container) {
    const QFileInfo fi(path);
    return QDir(fi.path()).filePath(stemOf(fi.fileName()) + containerSuffix(container));
}

QString defaultOutput(const QString& slidePath, const QString& container) {
    const QFileInfo fi(slidePath);
    // A slide stored as a folder (DICOM): name it after the folder, beside it.
    const QString stem = fi.isDir() ? fi.fileName() : stemOf(fi.fileName());
    const QDir dir = fi.dir();
    for (int n = 1; n < 1000; ++n) {
        const QString p = dir.filePath(QStringLiteral("%1_%2%3").arg(stem).arg(n, 3, 10, QLatin1Char('0')).arg(containerSuffix(container)));
        if (!QFileInfo::exists(p)) return p;
    }
    return dir.filePath(stem + QStringLiteral("_extract") + containerSuffix(container));
}

// ---- the job -----------------------------------------------------------------

namespace {
QString rectArg(const QRect& r) { return QStringLiteral("%1,%2,%3,%4").arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height()); }

// The command and its options, without the global flags.
QStringList commandArguments(const Job& j) {
    QStringList a;
    if (isFlat(j.container)) {
        // region: the rectangle scaled by 1/factor (it needs --scale even at
        // 1), one flat image named by its extension.
        a << QStringLiteral("region") << QStringLiteral("--rect") << rectArg(j.rect) << QStringLiteral("--scale")
          << QString::number(1.0 / std::max(1, j.factor), 'g', 10);
        if (j.container == QLatin1String("flat-jpeg") && j.quality > 0) a << QStringLiteral("--quality") << QString::number(j.quality);
        if (!j.icc.isEmpty() && j.icc != QLatin1String("embed")) a << QStringLiteral("--icc") << j.icc;
        if (j.force) a << QStringLiteral("--force");
        a << QStringLiteral("-o") << QDir::toNativeSeparators(j.output) << QDir::toNativeSeparators(j.input);
        return a;
    }
    const bool copyAll = j.wholeSlide && j.lossless && j.factor == 1;
    a << QStringLiteral("convert") << QStringLiteral("--to") << j.container;
    if (!copyAll) a << QStringLiteral("--rect") << rectArg(j.rect);
    if (copyAll) {
        // No transform and no codec: wsitools copies every level's tiles.
    } else if (j.lossless && j.factor == 1) {
        a << QStringLiteral("--lossless");
    } else {
        if (j.factor > 1) a << QStringLiteral("--factor") << QString::number(j.factor);
        if (!j.codec.isEmpty()) a << QStringLiteral("--codec") << j.codec;
        if (j.quality > 0) a << QStringLiteral("--quality") << QString::number(j.quality);
        if (j.tileSize > 0) a << QStringLiteral("--tile-size") << QString::number(j.tileSize);
    }
    if (!j.dropAssociated.isEmpty()) a << QStringLiteral("--drop-associated") << j.dropAssociated.join(QLatin1Char(','));
    if (!j.icc.isEmpty() && j.icc != QLatin1String("embed")) a << QStringLiteral("--icc") << j.icc;
    if (!j.description.isEmpty()) a << QStringLiteral("--description") << j.description;
    if (j.force) a << QStringLiteral("--force");
    a << QStringLiteral("-o") << QDir::toNativeSeparators(j.output) << QDir::toNativeSeparators(j.input);
    return a;
}
}  // namespace

QStringList arguments(const Job& j) {
    return QStringList{QStringLiteral("--progress"), QStringLiteral("json"), QStringLiteral("--error-format"), QStringLiteral("json"),
                       QStringLiteral("--cancel-on-stdin")} +
           commandArguments(j);
}

QString commandLine(const Job& j) {
    QStringList parts{QStringLiteral("wsitools")};
    for (const QString& a : commandArguments(j)) {
        const bool quote = a.isEmpty() || a.contains(QLatin1Char(' ')) || a.contains(QLatin1Char('"'));
        QString s = a;
        s.replace(QLatin1Char('"'), QLatin1String("\\\""));
        parts << (quote ? QLatin1Char('"') + s + QLatin1Char('"') : s);
    }
    return parts.join(QLatin1Char(' '));
}

QString durationText(qint64 ms) {
    if (ms < 0) ms = 0;
    if (ms < 10000) return QCoreApplication::translate("extract", "%1 s").arg(QLocale().toString(ms / 1000.0, 'f', 1));
    const qint64 s = (ms + 500) / 1000;
    if (s < 60) return QCoreApplication::translate("extract", "%1 s").arg(s);
    if (s < 3600) return QCoreApplication::translate("extract", "%1 min %2 s").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
    return QCoreApplication::translate("extract", "%1 h %2 min").arg(s / 3600).arg((s % 3600) / 60, 2, 10, QLatin1Char('0'));
}

QStringList dryRunArguments(const Job& j) {
    Job d = j;
    d.force = true;  // an existing output would stop it; a dry run writes nothing
    QStringList a = QStringList{QStringLiteral("--error-format"), QStringLiteral("json")} + commandArguments(d);
    // Before -o, with the command's other options.
    a.insert(a.size() - 3, QStringLiteral("--dry-run"));
    a.insert(a.size() - 3, QStringLiteral("--json"));
    return a;
}

bool parseEstimate(const QByteArray& json, Estimate* out, QString* error) {
    QJsonObject o;
    if (!parseObject(json, &o, error)) return false;
    Estimate e;
    e.bytes = qint64(o.value(QLatin1String("estimated_bytes")).toDouble());
    e.uncompressed = qint64(o.value(QLatin1String("uncompressed_bytes")).toDouble());
    const QJsonObject r = o.value(QLatin1String("resolved")).toObject();
    e.resolved = QRect(r.value(QLatin1String("x")).toInt(), r.value(QLatin1String("y")).toInt(), r.value(QLatin1String("w")).toInt(),
                       r.value(QLatin1String("h")).toInt());
    if (e.bytes <= 0) {
        if (error) *error = QCoreApplication::translate("extract", "wsitools' dry run gave no estimate");
        return false;
    }
    *out = e;
    return true;
}

QRect snapToTiles(const QRect& r, QSize tile, QSize slide) {
    if (tile.width() <= 0 || tile.height() <= 0) return r;
    const int x0 = r.x() / tile.width() * tile.width();
    const int y0 = r.y() / tile.height() * tile.height();
    const int x1 = std::min(slide.width(), (r.x() + r.width() + tile.width() - 1) / tile.width() * tile.width());
    const int y1 = std::min(slide.height(), (r.y() + r.height() + tile.height() - 1) / tile.height() * tile.height());
    return QRect(x0, y0, x1 - x0, y1 - y0);
}

QSize outputSize(QSize region, int factor, bool flat) {
    factor = std::max(1, factor);
    // region rounds to the nearest pixel (2001 halved is 1001).
    if (flat) return QSize(std::max(1, int(std::lround(double(region.width()) / factor))), std::max(1, int(std::lround(double(region.height()) / factor))));
    // convert rounds down (2001 halved is 1000).
    return QSize(std::max(1, region.width() / factor), std::max(1, region.height() / factor));
}

// ---- events ------------------------------------------------------------------

Event parseEvent(const QByteArray& line) {
    Event e;
    const QByteArray t = line.trimmed();
    const QJsonDocument d = t.startsWith('{') ? QJsonDocument::fromJson(t) : QJsonDocument();
    if (!d.isObject()) {
        e.message = QString::fromUtf8(t);
        return e;
    }
    const QJsonObject o = d.object();
    if (o.contains(QLatin1String("error"))) {
        const QJsonObject err = o.value(QLatin1String("error")).toObject();
        e.kind = Event::Error;
        e.code = err.value(QLatin1String("code")).toString();
        e.message = err.value(QLatin1String("message")).toString();
        return e;
    }
    const QString ev = o.value(QLatin1String("event")).toString();
    e.label = o.value(QLatin1String("label")).toString();
    e.done = o.value(QLatin1String("done")).toInteger();
    e.total = o.value(QLatin1String("total")).toInteger();
    e.unit = o.value(QLatin1String("unit")).toString();
    if (ev == QLatin1String("start")) e.kind = Event::Start;
    else if (ev == QLatin1String("phase")) e.kind = Event::Phase;
    else if (ev == QLatin1String("progress")) e.kind = Event::Progress;
    else if (ev == QLatin1String("done")) {
        e.kind = Event::Done;
        e.output = o.value(QLatin1String("output")).toString();
        e.bytes = o.value(QLatin1String("bytes")).toInteger();
    } else {
        e.message = QString::fromUtf8(t);  // a log record or an event we don't know
    }
    return e;
}

// ---- running wsitools ----------------------------------------------------------

Runner::Runner(QObject* parent) : QObject(parent) {}

Runner::~Runner() {
    if (!running()) return;
    // Closing its stdin cancels it; give it time to remove what it wrote.
    m_proc->disconnect(this);
    m_proc->closeWriteChannel();
    if (!m_proc->waitForFinished(15000)) m_proc->kill();
}

void Runner::start(const Job& job) {
    if (running()) return;
    delete m_proc;
    m_proc = new QProcess(this);
    m_buf.clear();
    m_output = job.output;
    m_error.clear();
    m_code.clear();
    m_lastLine.clear();
    m_bytes = 0;
    m_gotDone = m_canceled = false;
    connect(m_proc, &QProcess::readyReadStandardError, this, &Runner::readErr);
    connect(m_proc, &QProcess::finished, this, &Runner::done);
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        emit finished(false, m_output, 0, tr("Couldn't start wsitools: %1").arg(m_proc->errorString()), QString());
    });
    const QString exe = toolPath();
    if (exe.isEmpty()) {
        emit finished(false, m_output, 0, tr("wsitools didn't come with this OpenScope"), QString());
        return;
    }
    // Its stdin stays an open pipe: --cancel-on-stdin stops it when the pipe
    // closes or a "cancel" line arrives.
    m_proc->start(exe, arguments(job));
}

void Runner::cancel() {
    if (!running() || m_canceled) return;
    m_canceled = true;
    m_proc->write("cancel\n");
    m_proc->closeWriteChannel();
}

void Runner::readErr() {
    m_buf += m_proc->readAllStandardError();
    qsizetype nl;
    while ((nl = m_buf.indexOf('\n')) >= 0) {
        const QByteArray line = m_buf.left(nl);
        m_buf.remove(0, nl + 1);
        if (line.trimmed().isEmpty()) continue;
        const Event e = parseEvent(line);
        switch (e.kind) {
        case Event::Phase:
            emit phaseStarted(e.label, e.total, e.unit);
            emit progress(e.label, 0, e.total);
            break;
        case Event::Progress: emit progress(e.label, e.done, e.total); break;
        case Event::Done:
            m_gotDone = true;
            if (!e.output.isEmpty()) m_output = e.output;
            m_bytes = e.bytes;
            break;
        case Event::Error:
            m_error = e.message;
            m_code = e.code;
            break;
        case Event::Other:
            m_lastLine = e.message;
            emit message(e.message.trimmed());
            break;
        case Event::Start: emit started(); break;
        }
    }
}

void Runner::done(int exitCode, QProcess::ExitStatus status) {
    readErr();
    if (!m_buf.trimmed().isEmpty()) {
        m_buf += '\n';
        readErr();
    }
    // wsitools reports a relative output against its working directory,
    // which is ours.
    const QString out = QFileInfo(m_output).absoluteFilePath();
    if (status == QProcess::NormalExit && exitCode == 0 && m_gotDone) {
        emit finished(true, out, m_bytes, QString(), QString());
        return;
    }
    if (m_canceled || exitCode == 130 || m_code == QLatin1String("canceled")) {
        emit finished(false, out, 0, QString(), QStringLiteral("canceled"));
        return;
    }
    QString err = m_error;
    if (err.isEmpty()) err = m_lastLine;
    if (err.isEmpty()) err = status == QProcess::CrashExit ? tr("wsitools stopped unexpectedly") : tr("wsitools failed (exit code %1)").arg(exitCode);
    emit finished(false, out, 0, err, m_code);
}

bool runJson(const QStringList& args, QByteArray* out, QString* error, int timeoutMs) {
    const QString exe = toolPath();
    if (exe.isEmpty()) {
        if (error) *error = QCoreApplication::translate("extract", "wsitools didn't come with this OpenScope");
        return false;
    }
    QProcess p;
    p.start(exe, QStringList{QStringLiteral("--error-format"), QStringLiteral("json")} + args);
    if (!p.waitForStarted(5000)) {
        if (error) *error = QCoreApplication::translate("extract", "Couldn't start wsitools: %1").arg(p.errorString());
        return false;
    }
    p.closeWriteChannel();
    if (!p.waitForFinished(timeoutMs)) {
        p.kill();
        p.waitForFinished(2000);
        if (error) *error = QCoreApplication::translate("extract", "wsitools took too long to answer");
        return false;
    }
    if (p.exitCode() != 0) {
        QString msg;
        for (const QByteArray& line : p.readAllStandardError().split('\n')) {
            const Event e = parseEvent(line);
            if (e.kind == Event::Error) msg = e.message;
            else if (msg.isEmpty() && !e.message.isEmpty()) msg = e.message;
        }
        if (error) *error = msg.isEmpty() ? QCoreApplication::translate("extract", "wsitools failed (exit code %1)").arg(p.exitCode()) : msg;
        return false;
    }
    *out = p.readAllStandardOutput();
    return true;
}

// ---- annotations ---------------------------------------------------------------

namespace {
// QRectF's own tests treat a zero-height or zero-width box (a horizontal
// line, a point) as empty; these don't.
bool touches(const QRectF& b, const QRectF& r) {
    return b.right() >= r.left() && b.left() <= r.right() && b.bottom() >= r.top() && b.top() <= r.bottom();
}
bool within(const QRectF& b, const QRectF& r) {
    return b.left() >= r.left() && b.right() <= r.right() && b.top() >= r.top() && b.bottom() <= r.bottom();
}
}  // namespace

CarryCount carryAnnotations(const AnnotationModel& src, const QRectF& region, int factor, AnnotationModel* out) {
    CarryCount n;
    factor = std::max(1, factor);
    out->importDocument(src.layersJson());
    const geom::MultiPolygon box = {{geom::rectRing(region)}};
    const QTransform t = QTransform::fromTranslate(-region.x(), -region.y()) * QTransform::fromScale(1.0 / factor, 1.0 / factor);
    std::vector<FeatureId> ids;
    for (const Layer& l : out->layers()) ids.insert(ids.end(), l.features.begin(), l.features.end());
    std::vector<FeatureId> gone;
    std::vector<std::pair<FeatureId, Feature>> edits;
    for (FeatureId id : ids) {
        Feature f = *out->feature(id);
        if (!touches(f.bounds, region)) {
            gone.push_back(id);  // outside the region: not part of it
            continue;
        }
        bool clipped = false;
        switch (f.kind()) {
        case Feature::Kind::Area: {
            if (within(f.bounds, region)) break;
            const geom::MultiPolygon mp = geom::fromFeature(f);
            geom::MultiPolygon cut = geom::intersect(mp, box);
            if (cut.empty() || !geom::setGeometry(f, std::move(cut))) {
                gone.push_back(id);
                continue;
            }
            geom::dropShapeHints(f.properties);
            clipped = true;
            break;
        }
        case Feature::Kind::Point: {
            std::vector<std::vector<QPolygonF>> inside;
            for (const auto& part : f.parts)
                if (!part.empty() && !part[0].isEmpty() && region.contains(part[0][0])) inside.push_back(part);
            if (inside.empty()) {
                gone.push_back(id);
                continue;
            }
            if (inside.size() < f.parts.size()) {
                ++n.dropped;  // some of its points
                f.parts = std::move(inside);
                if (f.parts.size() == 1) f.geomType = QStringLiteral("Point");
            }
            break;
        }
        case Feature::Kind::Line:
            if (!within(f.bounds, region)) {
                ++n.dropped;
                gone.push_back(id);
                continue;
            }
            break;
        }
        geom::transform(f, t);
        // A circle's radius hint, in level 0 px, scales with it.
        if (f.properties.contains(QLatin1String("radius")))
            f.properties[QStringLiteral("radius")] = f.properties.value(QLatin1String("radius")).toDouble() / factor;
        if (clipped) ++n.clipped;
        else ++n.kept;
        edits.emplace_back(id, std::move(f));
    }
    out->remove(gone, QString());
    out->modify(std::move(edits), QString());
    out->undoStack()->clear();
    return n;
}

}  // namespace extract
