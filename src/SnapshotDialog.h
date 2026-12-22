// Snapshot dialog: save the view or the whole slide as a picture (PNG, JPEG,
// BMP), or copy it to the clipboard. Modal; the picture is rendered on a
// worker thread with progress and Cancel.
#pragma once

#include <QDialog>
#include <QImage>
#include <QPointF>
#include <QSizeF>

#include <atomic>
#include <thread>

#include "Snapshot.h"

class Slide;
class AnnotationModel;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QRadioButton;
class QSpinBox;

class SnapshotDialog : public QDialog {
    Q_OBJECT
public:
    // What the view shows now.
    struct View {
        QPointF center;   // level-0 px
        double scale = 1;  // logical px per level-0 px
        QSizeF logical;   // the canvas, logical px
        int rotation = 0;
        double dpr = 1;
    };
    // `slide` and `annotations` must outlive the dialog (it's modal).
    SnapshotDialog(const Slide& slide, const AnnotationModel* annotations, const View& view, QWidget* parent = nullptr);
    ~SnapshotDialog() override;

    snapshot::Request request() const;  // as the dialog is set now

signals:
    void saved(const QString& path);

protected:
    void closeEvent(QCloseEvent* e) override;
    void reject() override;

private:
    enum class Target { File, Clipboard };
    void updateState();
    void browse();
    void start(Target t);
    void finished(QImage image, QString error, Target t);
    void setRunning(bool on);

    const Slide& m_slide;
    const AnnotationModel* m_annotations;
    View m_view;

    QRadioButton* m_areaView;
    QRadioButton* m_areaSlide;
    QComboBox* m_size;
    QLabel* m_outSize;
    QComboBox* m_background;
    QCheckBox* m_withAnnotations;
    QCheckBox* m_scaleBar;
    QComboBox* m_barStyle;
    QCheckBox* m_barAuto;
    QDoubleSpinBox* m_barLength;
    QComboBox* m_barCorner;
    QLabel* m_barNote;
    QComboBox* m_format;
    QLineEdit* m_output;
    QSpinBox* m_quality;
    QLabel* m_qualityLabel;
    QProgressBar* m_progress;
    QLabel* m_status;
    QPushButton* m_save;
    QPushButton* m_copy;
    QPushButton* m_cancel;
    QPushButton* m_show;
    QPushButton* m_close;
    bool m_outputEdited = false;
    QString m_lastSaved;

    std::thread m_worker;
    std::atomic<bool> m_cancelFlag{false};
    bool m_running = false;
    bool m_closeWhenDone = false;
};
