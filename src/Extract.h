// Extract Region (issue #9): crop, scale and convert the open slide, as Aperio
// ImageScope's Extract Region does, by running the wsitools CLI bundled
// beside the exe (cmake/wsitools.cmake) through its machine interface
// (wsitools docs/machine-interface.md): `capabilities --json` for the
// choices, `info --json` for the source, `convert --dry-run --json` for the
// size estimate, `--progress json`, `--error-format json` and
// `--cancel-on-stdin` for the run. Slides go through `convert`; flat images
// (PNG, JPEG, TIFF) through `region`.
//
// Waiting on wsitools: scaling slides other than by powers of 2 (#136),
// rotating the pyramid (#138).
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QRect>
#include <QString>
#include <QStringList>

#include <vector>

class AnnotationModel;

namespace extract {

// The bundled wsitools (apppaths::helperPath; empty if it isn't there).
QString toolPath();

// One `convert --to` target, as `capabilities --json` lists it.
struct Container {
    QString name;              // the --to value: "svs", "ome-tiff", "dicom", ...
    QStringList codecs;        // conformant --codec values, in wsitools' order
    QStringList losslessFrom;  // source codecs a lossless crop can copy
    int losslessTileSize = 0;  // ... and only square tiles of this size (Iris: 256); 0: any
    int fixedTileSize = 0;     // the only tile size it writes (Iris: 256); 0: any
    QStringList dropAssociated;  // associated images it can leave out ("label", "overview", ...)
    bool description = false;    // keeps a --description
};
struct Capabilities {
    QString version;
    std::vector<Container> containers;
    QStringList encoders;  // codecs this build can write
    QStringList commands;  // "convert", "region", ...
    bool iccApply = false;  // --icc apply (built with lcms2)
    const Container* find(const QString& name) const;
};
bool parseCapabilities(const QByteArray& json, Capabilities* out, QString* error);

// What `info --json` says about the slide.
struct SourceInfo {
    QString format;  // "svs", "generic-tiff", "dicom", "mrxs", ...
    QString codec;   // level 0's compression: "jpeg", "jpeg2000", "lzw", ...
    // Level 0's tiles as wsitools reads them, which a lossless crop copies
    // (an NDPI has no tiles of its own: wsitools cuts its JPEG into 512s).
    QSize tile;
    qint64 iccBytes = 0;  // its ICC profile's size; 0: it has none
    // Its associated images, as wsitools names them ("thumbnail", "label",
    // "overview", "macro", ...), in its order.
    struct Associated {
        QString type;
        QSize size;
    };
    std::vector<Associated> associated;
};
// "Label", "Macro", ... for an associated image's type.
QString associatedLabel(const QString& type);
bool parseInfo(const QByteArray& json, SourceInfo* out, QString* error);

// Flat images, written by `region` rather than `convert`: "flat-png",
// "flat-jpeg", "flat-tiff". Offered when wsitools has `region`.
bool isFlat(const QString& container);
QStringList flatFormats();
// Whether `convert --dry-run` can report this job (not into DZI, SZI, or IFE
// without --lossless; never a flat image).
struct Job;
bool hasDryRun(const Job& j);
// Whether tiles of `tile` px can go into `container` as they are: the
// TIFF-based ones (SVS, TIFF, OME-TIFF, COG-WSI, BIF) need multiples of 16
// (an MRXS's are 340 x 256; wsitools writes them anyway, wsitools#278).
bool tileFits(const QString& container, QSize tile);

// The target that writes the same kind of file as `sourceFormat` ("svs" for
// "svs", "tiff" for "generic-tiff", ...), or "" when wsitools has no writer
// for it (NDPI, MIRAX, Philips, ...).
QString sameFormatTarget(const QString& sourceFormat);
// For people: "SVS (Aperio)", "OME-TIFF", "DICOM", ...
QString containerLabel(const QString& name);
// The output's file name ending: ".svs", ".ome.tif", ...; "" for DICOM,
// which is written as a folder.
QString containerSuffix(const QString& name);
// `path` with its slide ending replaced by the container's (".ome.tif" and
// other double endings included).
QString withSuffix(const QString& path, const QString& container);
// "<folder>/<stem>_001<suffix>", the first number not taken.
QString defaultOutput(const QString& slidePath, const QString& container);

// One extraction.
struct Job {
    QString input, output;
    QRect rect;               // level 0 px; must lie within the slide
    int factor = 1;           // 1, 2, 4, 8 or 16
    QString container;        // --to, or a flat image (isFlat)
    QString codec;            // --codec; ignored when lossless
    int quality = 0;          // 1-100, or 0 for the codec's default
    int tileSize = 0;         // 0: the source's
    bool lossless = false;    // copy level 0's tiles (factor 1 only)
    QStringList dropAssociated;  // associated images left out (--drop-associated)
    QString icc;              // --icc: "embed" (wsitools' default, not passed), "apply", "ignore"
    QString description;      // --description; "" for none
    bool force = false;       // overwrite
    // Convert Slide: the whole slide (rect is all of it). With lossless,
    // a plain convert (no --rect, no --lossless): every level's tiles are
    // copied as they are, where a whole-slide crop would re-encode the
    // smaller levels.
    bool wholeSlide = false;
};
QStringList arguments(const Job& j);
// `convert ... --dry-run --json` for the job (hasDryRun): what it would
// write, without --progress or --cancel-on-stdin, and --force so an existing
// output doesn't stop it (a dry run writes nothing).
QStringList dryRunArguments(const Job& j);
// The job as one would type it: "wsitools convert ...", without the options
// that are for OpenScope (progress, errors as JSON, cancel), quoted where
// needed. For the dialog's details.
QString commandLine(const Job& j);
// A length of time, as the dialog shows it: "0.8 s", "12 s", "1 min 05 s",
// "1 h 02 min".
QString durationText(qint64 ms);
// What the dry run reports.
struct Estimate {
    qint64 bytes = 0;         // the output's estimated size
    qint64 uncompressed = 0;  // all its levels, decoded
    QRect resolved;           // the rectangle it writes (grown to the tile grid when lossless)
};
bool parseEstimate(const QByteArray& json, Estimate* out, QString* error);
// Whether a description can go into the container as typed: SVS, TIFF and
// COG-WSI keep it as ASCII.
bool descriptionFits(const QString& container, const QString& text);

// The rectangle a lossless crop writes: `r` grown to the source's tile grid,
// within the slide.
QRect snapToTiles(const QRect& r, QSize tile, QSize slide);
// The extracted slide's level 0 size: rounded down, as convert does. A flat
// image's is rounded to the nearest pixel, as region does.
QSize outputSize(QSize region, int factor, bool flat = false);

// A line of wsitools' stderr under --progress json / --error-format json.
struct Event {
    enum Kind { Other, Start, Phase, Progress, Done, Error } kind = Other;
    QString label;        // phase, progress
    qint64 done = 0, total = 0;
    QString unit;         // phase: what total counts ("tiles"); may be empty
    QString output;       // done
    qint64 bytes = 0;     // done
    QString code;         // error: "output_exists", "canceled", ...
    QString message;      // error; for Other, the line itself
};
Event parseEvent(const QByteArray& line);

// Runs one job. Emits progress while it works and finished once.
class Runner : public QObject {
    Q_OBJECT
public:
    explicit Runner(QObject* parent = nullptr);
    ~Runner() override;  // cancels a running job and waits for it to clean up
    bool running() const { return m_proc && m_proc->state() != QProcess::NotRunning; }
    void start(const Job& job);
    // Asks wsitools to stop: it removes what it wrote and exits.
    void cancel();

signals:
    // wsitools is under way (its start event).
    void started();
    // A phase begins: `total` of `unit` ("tiles") to do; 0: not known.
    void phaseStarted(const QString& phase, qint64 total, const QString& unit);
    // `total` 0: the length isn't known.
    void progress(const QString& phase, qint64 done, qint64 total);
    // A line wsitools logged that isn't an event ("wrote x.tif (165.5 MB)").
    void message(const QString& line);
    // ok: `output` was written (`bytes`). Else `error` says why ("" when
    // canceled); `code` is wsitools' error code.
    void finished(bool ok, const QString& output, qint64 bytes, const QString& error, const QString& code);

private:
    void readErr();
    void done(int exitCode, QProcess::ExitStatus status);
    QProcess* m_proc = nullptr;
    QByteArray m_buf;
    QString m_output, m_error, m_code, m_lastLine;
    qint64 m_bytes = 0;
    bool m_gotDone = false, m_canceled = false;
};

// Runs `wsitools <args>` and returns its stdout (capabilities, info). False
// with `error` set when it fails or takes longer than `timeoutMs`.
bool runJson(const QStringList& args, QByteArray* out, QString* error, int timeoutMs = 20000);

// The annotations of `src` that fall within `region` (level 0 px), as they
// belong on the extracted slide: moved to its origin and scaled down by
// `factor`, into `out` (empty), with src's layers and classes. Areas are
// clipped at the region's edge, points outside it dropped; lines are kept
// only when wholly inside.
struct CarryCount {
    int kept = 0;     // as they were (moved and scaled)
    int clipped = 0;  // areas cut at the edge
    int dropped = 0;  // lines and points crossing or outside the edge
};
CarryCount carryAnnotations(const AnnotationModel& src, const QRectF& region, int factor, AnnotationModel* out);

}  // namespace extract
