// Annotation file I/O through wsi-annotations (spec 1.0: its model.md, and
// formats.md for each vendor format). Every format is read into, and written
// from, the canonical JSON document, which is what AnnotationModel loads
// (importDocument) and produces (layersJson). The library's own types stay
// in AnnotationIO.cpp.
#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace annio {

// The slide's geometry (model.md, "Slide geometry"). Formats in physical
// units need it: NDPA stores nm from the slide center, so reading or writing
// one takes all of it, the offset included.
struct SlideGeometry {
    double width = 0, height = 0;  // level-0 px
    double mppX = 0, mppY = 0;     // µm per level-0 px; 0 when unknown
    bool hasOffset = false;        // Hamamatsu: NDPI tags 65422 and 65423
    double offsetXnm = 0, offsetYnm = 0;
};

// Something a reader changed, skipped or couldn't use (an Issue), or that a
// writer couldn't put in its format (a Drop).
struct Note {
    bool error = false;  // issues only: an error rather than a warning
    QString code;        // stable: "feature-skipped", or a drop's "holes", "classes", ...
    QString message;     // for people
    QString where;       // a JSON pointer (issues), or a feature's or layer's id (drops)
};

enum class Format { Json, Qupath, Geojson, Aperio, Ndpa, Asap, Histomicstk };

struct FormatInfo {
    Format format;
    QString label;   // menu text, with its & mnemonic
    QString title;   // the save dialog's title
    QString suffix;  // the default file name's ending: ".xml", ".ndpi.ndpa", ...
    QString filter;  // the save dialog's filter
};
// The formats the library writes, in menu order.
const QList<FormatInfo>& exportFormats();
const FormatInfo& formatInfo(Format f);
// The open dialog's filters: every format the library reads.
QString importFilter();

struct ReadResult {
    QJsonObject document;  // canonical JSON
    QString format;        // what the data was: "json", "qupath", "aperio", "ndpa", ...
    QList<Note> issues;
};
// Reads annotations in any format the library knows (by their content).
// `name` names the layer of inputs without layers (a GeoJSON collection):
// normally the file's base name. Where the slide is known, it wins over what
// the file says, and a mismatch is reported. False + error when the data
// can't be read at all.
bool read(const QByteArray& data, const QString& name, const std::optional<SlideGeometry>& slide, ReadResult* out,
          QString* error);

struct WriteResult {
    QByteArray data;
    QList<Note> issues;  // the document as the library read it (repairs, normally none)
    QList<Note> drops;   // what the format couldn't hold
};
// Writes a canonical document (AnnotationModel::layersJson) as `format`,
// with the slide's geometry when it's known.
bool write(const QJsonObject& document, Format format, const std::optional<SlideGeometry>& slide, WriteResult* out,
           QString* error);

// Annotation files vendors keep beside a slide, that exist: <slide>.ndpa
// (NDP.view), <stem>.xml (ImageScope, ASAP, HALO), <stem>.geojson. The
// slide's folder for a folder slide is not searched.
QStringList sidecarsFor(const QString& slidePath);

// Notes as text for people: one line per kind (code), with how many there
// were and the first one's message; at most `maxLines`.
QString summarize(const QList<Note>& notes, int maxLines = 12);
// Every note, one per line.
QString details(const QList<Note>& notes);

}  // namespace annio
