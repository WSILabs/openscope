#include "AnnotationIO.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonParseError>

#include <exception>
#include <string>
#include <string_view>

#include "wsiannotations/formats.hpp"
#include "wsiannotations/json.hpp"

namespace wa = wsiannotations;

namespace annio {

namespace {

QString tr(const char* s, const char* c = nullptr, int n = -1) { return QCoreApplication::translate("annio", s, c, n); }

QString qs(const std::string& s) { return QString::fromStdString(s); }

std::string_view view(const QByteArray& b) { return std::string_view(b.constData(), size_t(b.size())); }

std::optional<wa::Slide> toSlide(const std::optional<SlideGeometry>& g) {
    if (!g) return std::nullopt;
    wa::Slide s;
    if (g->width > 0 && g->height > 0) {
        s.width = g->width;
        s.height = g->height;
    }
    if (g->mppX > 0 && g->mppY > 0) {
        s.mppX = g->mppX;
        s.mppY = g->mppY;
    }
    if (g->hasOffset) {
        s.offsetXnm = g->offsetXnm;
        s.offsetYnm = g->offsetYnm;
    }
    if (!s.width && !s.mppX && !s.offsetXnm) return std::nullopt;
    return s;
}

QList<Note> notesOf(const std::vector<wa::Issue>& issues) {
    QList<Note> out;
    out.reserve(qsizetype(issues.size()));
    for (const wa::Issue& i : issues)
        out.append({i.severity == wa::Issue::Severity::Error, qs(i.code), qs(i.message), qs(i.path)});
    return out;
}

}  // namespace

const QList<FormatInfo>& exportFormats() {
    static const QList<FormatInfo> formats{
        {Format::Json, tr("&wsi-annotations / wsi-viewer Layers…"), tr("Export wsi-annotations Document"),
         QStringLiteral("_annotations.json"), tr("wsi-annotations / wsi-viewer layers (*.json)")},
        {Format::Qupath, tr("GeoJSON (&QuPath)…"), tr("Export QuPath GeoJSON"), QStringLiteral(".geojson"),
         tr("GeoJSON (*.geojson *.json)")},
        {Format::Geojson, tr("&Plain GeoJSON…"), tr("Export Plain GeoJSON"), QStringLiteral(".geojson"),
         tr("GeoJSON (*.geojson *.json)")},
        {Format::Aperio, tr("&Aperio ImageScope XML…"), tr("Export Aperio ImageScope XML"), QStringLiteral(".xml"),
         tr("Aperio ImageScope XML (*.xml)")},
        {Format::Ndpa, tr("&Hamamatsu NDPA…"), tr("Export Hamamatsu NDPA"), QStringLiteral(".ndpi.ndpa"),
         tr("Hamamatsu NDPA (*.ndpa)")},
        {Format::Asap, tr("A&SAP XML…"), tr("Export ASAP XML"), QStringLiteral("_asap.xml"), tr("ASAP XML (*.xml)")},
        {Format::Histomicstk, tr("Histomics&TK / DSA JSON…"), tr("Export HistomicsTK JSON"),
         QStringLiteral("_histomicstk.json"), tr("HistomicsTK / DSA JSON (*.json)")},
    };
    return formats;
}

const FormatInfo& formatInfo(Format f) {
    for (const FormatInfo& i : exportFormats())
        if (i.format == f) return i;
    return exportFormats().front();
}

QString importFilter() {
    return tr("Annotations (*.json *.geojson *.xml *.ndpa *.dcm);;"
              "wsi-annotations, wsi-viewer, GeoJSON, QuPath, HistomicsTK (*.json *.geojson);;"
              "Aperio ImageScope, HALO, ASAP, BioImagene XML (*.xml);;"
              "Hamamatsu NDPA (*.ndpa);;"
              "DICOM bulk annotations (*.dcm);;"
              "All files (*)");
}

bool read(const QByteArray& data, const QString& name, const std::optional<SlideGeometry>& slide, ReadResult* out,
          QString* error) {
    try {
        wa::ReadOptions opt;
        if (!name.isEmpty()) opt.name = name.toStdString();
        opt.slide = toSlide(slide);
        const std::string_view in = view(data);
        wa::ReadResult r = wa::readAnnotations(in, opt);
        const QByteArray json = QByteArray::fromStdString(wa::writeJson(r.document));
        QJsonParseError pe;
        const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
        if (!doc.isObject()) {
            if (error) *error = tr("The library wrote a document Qt can't read: %1").arg(pe.errorString());
            return false;
        }
        out->document = doc.object();
        out->format = QString::fromLatin1(wa::formatName(wa::detectFormat(in)));
        out->issues = notesOf(r.issues);
        return true;
    } catch (const std::exception& e) {
        if (error) *error = qs(e.what());
        return false;
    }
}

bool write(const QJsonObject& document, Format format, const std::optional<SlideGeometry>& slide, WriteResult* out,
           QString* error) {
    try {
        const QByteArray json = QJsonDocument(document).toJson(QJsonDocument::Compact);
        wa::ReadResult r = wa::readJson(view(json));
        out->issues = notesOf(r.issues);
        wa::Document& doc = r.document;
        // The open slide's geometry, over whatever the document carried.
        if (std::optional<wa::Slide> s = toSlide(slide)) {
            if (doc.slide) s->extra = doc.slide->extra;
            doc.slide = std::move(s);
        }
        wa::FormatWriteResult w;
        switch (format) {
        case Format::Json: w.text = wa::writeJson(doc, wa::WriteOptions{true}); break;
        case Format::Qupath: w = wa::writeQupath(doc, true); break;
        case Format::Geojson: w = wa::writeGeojson(doc, true); break;
        case Format::Aperio: w = wa::writeAperio(doc); break;
        case Format::Ndpa: w = wa::writeNdpa(doc); break;
        case Format::Asap: w = wa::writeAsap(doc); break;
        case Format::Histomicstk: w = wa::writeHistomicstk(doc); break;
        }
        out->data = QByteArray::fromStdString(w.text);
        out->drops.clear();
        for (const wa::Drop& d : w.drops) out->drops.append({false, qs(d.what), qs(d.detail), qs(d.where)});
        return true;
    } catch (const std::exception& e) {
        if (error) *error = qs(e.what());
        return false;
    }
}

QStringList sidecarsFor(const QString& slidePath) {
    const QFileInfo fi(slidePath);
    if (!fi.isFile()) return {};
    const QDir dir = fi.dir();
    const QString stem = fi.completeBaseName();
    QStringList out;
    for (const QString& p : {fi.absoluteFilePath() + QStringLiteral(".ndpa"), dir.filePath(stem + QStringLiteral(".xml")),
                             dir.filePath(stem + QStringLiteral(".geojson"))})
        if (QFileInfo(p).isFile()) out << p;
    return out;
}

QString summarize(const QList<Note>& notes, int maxLines) {
    QStringList codes;
    QHash<QString, QPair<int, QString>> byCode;  // code -> (count, first message)
    for (const Note& n : notes) {
        auto it = byCode.find(n.code);
        if (it == byCode.end()) {
            codes << n.code;
            byCode.insert(n.code, {1, n.message});
        } else {
            ++it->first;
        }
    }
    QStringList lines;
    for (const QString& c : codes) {
        if (lines.size() == maxLines) {
            lines << tr("… and %n more kind(s)", nullptr, int(codes.size()) - maxLines);
            break;
        }
        const auto& [count, message] = byCode.value(c);
        lines << (count > 1 ? tr("%1 (%2 times)").arg(message).arg(count) : message);
    }
    return lines.join(QLatin1Char('\n'));
}

QString details(const QList<Note>& notes) {
    QStringList lines;
    for (const Note& n : notes)
        lines << QStringLiteral("%1%2 [%3]%4")
                     .arg(n.error ? tr("error: ") : QString(), n.message, n.code,
                          n.where.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(n.where));
    return lines.join(QLatin1Char('\n'));
}

}  // namespace annio
