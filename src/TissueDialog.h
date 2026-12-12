// Annotations > Find Tissue: the tissue finder's settings, with a live
// preview of what it finds on a picture of the whole slide.
#pragma once

#include <QDialog>
#include <QImage>

#include <atomic>
#include <memory>
#include <vector>

#include "Tissue.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QDialogButtonBox;
class Slide;

class TissueDialog : public QDialog {
    Q_OBJECT
public:
    enum Output { TissueOnly, BackgroundOnly, Both };

    // `slide` must outlive the dialog.
    TissueDialog(const Slide* slide, QWidget* parent = nullptr);
    ~TissueDialog() override;

    // What to add, once accepted: the shapes (level-0 px), each named
    // "Tissue" or "Background". Empty ones are left out.
    struct Result {
        QString name;
        geom::MultiPolygon shape;
    };
    std::vector<Result> results() const;

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void load();  // reads the picture at the chosen detail, off the UI thread
    void loaded(QImage img, tissue::Scores&& sc);
    tissue::Params params() const;
    double umPerPx() const;  // of the picture (0: the slide has no scale)
    void update();           // the mask and the preview
    void showPreview();
    void saveSettings() const;

    const Slide* m_slide;
    std::shared_ptr<std::atomic<bool>> m_cancel;
    QImage m_image;
    tissue::Scores m_scores;
    std::vector<uint8_t> m_mask;
    QImage m_shown;  // the picture with the mask tinted

    QLabel* m_preview;
    QLabel* m_status;
    QComboBox* m_output;
    QComboBox* m_detail;
    QCheckBox* m_auto;
    QDoubleSpinBox* m_threshold;
    QDoubleSpinBox* m_bridge;
    QDoubleSpinBox* m_minPiece;
    QDoubleSpinBox* m_minHole;
    QCheckBox* m_allHoles;
    QDialogButtonBox* m_buttons;
};
