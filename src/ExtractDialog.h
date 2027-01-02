// Extract Region (issue #9) and File > Convert Slide: the dialog, laid out like Aperio
// ImageScope's Extract Image Region. It stays open (modeless) while the
// slide's rectangle is shown on the view, and runs the job itself, with
// progress and Cancel. The work is wsitools' (Extract.h).
#pragma once

#include <QDialog>
#include <QElapsedTimer>
#include <QPointer>
#include <QProcess>
#include <QRect>

#include <memory>

#include "Extract.h"

class AnnotationModel;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class Slide;

class ExtractDialog : public QDialog {
    Q_OBJECT
public:
    // What the dialog needs of the slide, copied: the slide on screen may
    // change while a job runs.
    struct Source {
        QString path;
        QSize size;         // level 0 px
        QSize tile;         // level 0's tile size
        double mag = 0;     // objective magnification; 0 if unknown
        double mpp = 0;     // µm per level 0 px; 0 if unknown
        bool fluorescence = false;
        int storedTurn = 0;  // Slide::defaultRotation: stored turned (MIRAX)
        int viewRotation = 0;  // how it's shown now
    };
    static Source sourceOf(const Slide& s, int viewRotation);

    // Region: Extract Region, a rectangle of the slide (the toolbar's tool).
    // WholeSlide: File > Convert Slide, the same without the rectangle: the
    // whole slide into another format or size, with no region to set or
    // outline on the view, and no flat images (a whole slide rarely fits in
    // one).
    enum class Mode { Region, WholeSlide };
    // `annotations`: the slide's, read when Extract is pressed. `region` is
    // ignored for WholeSlide.
    ExtractDialog(const Source& src, QRect region, const AnnotationModel* annotations, QWidget* parent = nullptr,
                  Mode mode = Mode::Region);
    ~ExtractDialog() override;

    const QString& slidePath() const { return m_src.path; }
    Mode mode() const { return m_mode; }
    bool running() const;
    // A new rectangle from the view (the tool). WholeSlide keeps the whole
    // slide.
    void setRegion(QRect r);
    // The slide's annotations: null while another slide is shown (the
    // view's model holds that one's), set again when this one's back. Also
    // shows the outline again (regionChanged).
    void setAnnotations(const AnnotationModel* annotations) {
        m_annotations = annotations;
        updateState();
    }

signals:
    // The rectangle as asked for, and as it will be written (a lossless crop
    // snaps to the tile grid), in level 0 px; empty when the dialog closes.
    void regionChanged(QRect requested, QRect written);
    // Open the slide written: the Open button, or Open When Done.
    void openRequested(const QString& path);

protected:
    void closeEvent(QCloseEvent* e) override;
    void reject() override;

private:
    void queryWsitools();  // capabilities and the slide's info, off the UI thread
    void ready();          // both arrived: fill the choices
    void fillCodecs();
    void updateState();    // enabled controls, the size labels, the notes
    QRect requested() const;
    QRect written() const;
    int factor() const;
    bool losslessPossible() const;
    // Why a lossless copy can't be made (for its tooltip); "" when it can,
    // or when there's nothing to say.
    QString losslessBlocked() const;
    // Level 0's tiles as wsitools reads them (what a lossless crop copies
    // and snaps to); the slide's own until wsitools' info arrives.
    QSize sourceTile() const;
    // A format with one tile size (Iris): the Tile Size choice is set to it
    // and locked, and given back when another format is picked.
    bool m_tileForced = false;
    int m_tileBefore = 0;
    // Whether wsitools can copy this slide's tiles at all: a one-tile
    // lossless crop's dry run, when the dialog opens. A stitched scan (MRXS,
    // BIF: its tiles overlap) can't; nothing else says so (wsitools#279).
    void probeLossless();
    QString m_losslessRefused;  // wsitools' reason; "" when it can (or not asked)
    void browse();
    void start();
    void finished(bool ok, const QString& output, qint64 bytes, const QString& error, const QString& code);
    void setRunning(bool on);

    Source m_src;
    Mode m_mode;
    const AnnotationModel* m_annotations;
    extract::Capabilities m_caps;
    extract::SourceInfo m_info;
    QString m_queryError;
    int m_queriesLeft = 2;
    bool m_outputEdited = false;  // the user chose the name; don't rename it
    extract::Runner* m_runner;
    std::unique_ptr<AnnotationModel> m_carried;  // for the slide being written
    extract::CarryCount m_carryCount;
    QString m_lastOutput;

    QLineEdit* m_output;
    QSpinBox *m_x, *m_y, *m_w, *m_h;
    QComboBox* m_scale;
    QLabel *m_outSize, *m_rawSize;
    QComboBox *m_format, *m_codec, *m_tile;
    QSpinBox* m_quality;
    QCheckBox *m_lossless, *m_withAnnotations;
    // One box per associated image the slide has (from wsitools' info), by
    // wsitools' type name; m_assocNote stands in until info arrives, or
    // when there are none.
    std::vector<std::pair<QString, QCheckBox*>> m_assoc;
    class QVBoxLayout* m_assocLayout;
    QLabel* m_assocNote;
    class QGroupBox* m_withBox;  // Include: the associated images and the shapes
    void fillAssociated();
    QStringList dropAssociated() const;  // unchecked images the format can leave out

    QLineEdit* m_description;
    class QRadioButton *m_iccEmbed, *m_iccApply, *m_iccIgnore;
    QString icc() const;  // "embed", "apply" or "ignore"
    // The job as the dialog stands (without the output check start() does).
    extract::Job job() const;
    bool flat() const;  // a flat image is chosen (extract::isFlat)

    // The size estimate: wsitools' dry run of the job, run a moment after
    // the choices stop changing; a newer one replaces one still running.
    QLabel* m_estimate;
    class QTimer* m_estimateTimer;
    QPointer<QProcess> m_estimateProc;
    QStringList m_estimateArgs;  // what the shown (or running) estimate is for
    extract::Estimate m_estimated;
    QString m_estimateError, m_estimateCode;
    void runEstimate();
    QStringList estimateArgs() const;  // the dry run for the choices now; empty: none
    QLabel* m_note;
    QProgressBar* m_progress;
    QLabel* m_status;
    // Open When Done (kept in the settings); off for the flat images, which
    // OpenScope can't open.
    QCheckBox* m_openWhenDone;
    // The job's progress as it runs: what wsitools is doing, how far, the
    // time so far and (once it can tell) what's left; and the Details log:
    // the command, its phases and messages, with the time of each.
    QElapsedTimer m_clock, m_phaseClock;
    class QTimer* m_tick;  // refreshes the times each second
    bool m_started = false;
    QString m_phase, m_unit;
    qint64 m_done = 0, m_total = 0;
    qint64 m_uncompressed = 0;  // the estimate's, if it was for this job
    class QToolButton* m_details;
    class QPlainTextEdit* m_log;
    void showProgress();
    void log(const QString& line);
    QPushButton *m_extract, *m_cancel, *m_open, *m_show, *m_close;
};
