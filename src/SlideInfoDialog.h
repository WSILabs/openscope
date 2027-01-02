// Slide Info (View > Slide Info, or a Gallery card's Info): what the file
// says about a slide, in tabs.
//  - Information: format, scanner, description, size, resolution, pixel
//    format, focal planes, compression, file size and ratio, color profile;
//    the pyramid's levels; a fluorescence slide's channels.
//  - Metadata: every vendor property, filterable.
//  - One tab per associated image (label, macro, thumbnail, ...), at its
//    own size in an ImageViewer: fitted, zoom and pan.
// Copy puts all of it on the clipboard as text.
#pragma once

#include <QDialog>

class Slide;

class SlideInfoDialog : public QDialog {
    Q_OBJECT
public:
    explicit SlideInfoDialog(const Slide& slide, QWidget* parent = nullptr);
    // Everything shown, as text (what Copy copies).
    QString text() const { return m_text; }

private:
    QString m_text;
};
