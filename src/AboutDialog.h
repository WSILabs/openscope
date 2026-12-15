// Help > About OpenScope: the app's icon, version and purpose; the versions
// of what it's built on (Qt, libwsireader, ONNX Runtime, wsi-annotations) and
// of its models; the graphics adapter and OS; where settings and annotations
// are kept. Copy Details puts that text on the clipboard for bug reports;
// Third-Party Notices shows THIRD-PARTY-NOTICES.txt from beside the exe
// (CMake writes it into the build folder; package.sh ships it).
//
// Help > Quick Reference (F1): the mouse and keyboard summary, scrollable.
#pragma once

#include <QDialog>
#include <QString>
#include <QVector>

#include <utility>

class AboutDialog : public QDialog {
    Q_OBJECT
public:
    // `graphics`: the slide view's adapter ("D3D11 / AMD Radeon ...").
    explicit AboutDialog(const QString& graphics, QWidget* parent = nullptr);

    // Name and value of each line under the title, in order.
    const QVector<std::pair<QString, QString>>& details() const { return m_details; }
    // details() as plain text, as Copy Details copies it.
    QString detailsText() const;

    // THIRD-PARTY-NOTICES.txt beside the exe ("" when it's missing).
    static QString noticesFile();
    // Shows it in a window of its own, with its links working.
    static void showNotices(QWidget* parent);
    // Plain text as HTML (<pre>) with its web addresses linked, and its
    // LICENSES\... paths linked to the files when they're in `appDir`.
    static QString linkify(const QString& text, const QString& appDir);

private:
    QVector<std::pair<QString, QString>> m_details;
};

class QuickReferenceDialog : public QDialog {
    Q_OBJECT
public:
    explicit QuickReferenceDialog(QWidget* parent = nullptr);
};
