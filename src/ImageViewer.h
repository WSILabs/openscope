// ImageViewer: one picture (a slide's label, macro, thumbnail, ...) shown
// fitted to the widget, with zoom and pan like the slide's own view: the
// wheel zooms about the pointer, dragging pans, double-click switches between
// fitted and 100%, and + / - / 0 / 1 do the same from the keyboard. A bar of
// controls (zoom out, the zoom, zoom in, Fit, Actual Size) goes with it
// (ImageViewer::withControls).
#pragma once

#include <QImage>
#include <QPointF>
#include <QWidget>

class QLabel;

class ImageViewer : public QWidget {
    Q_OBJECT
public:
    explicit ImageViewer(QWidget* parent = nullptr);
    // The picture, shown fitted.
    void setImage(const QImage& image);
    const QImage& image() const { return m_image; }

    double scale() const { return m_scale; }  // screen px per image px (logical)
    bool fitted() const { return m_fit; }
    double fitScale() const;  // the scale that fits the whole picture
    // Zoom to `scale` about `anchor` (widget px; default the center).
    void zoomTo(double scale, QPointF anchor = QPointF(-1, -1));
    void zoomBy(double factor, QPointF anchor = QPointF(-1, -1));
    void fit();
    void actualSize();  // 100%: one image pixel per screen (device) pixel
    // The image point at the widget's center.
    QPointF center() const { return m_center; }

    // The viewer under a bar of controls, in one widget; `caption` goes at
    // the bar's left.
    static QWidget* withControls(ImageViewer* viewer, const QString& caption, QWidget* parent = nullptr);

signals:
    void zoomChanged(double scale);

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    QSize sizeHint() const override { return QSize(480, 360); }

private:
    double minScale() const;
    double maxScale() const { return 16.0; }
    bool pannable() const;  // bigger than the view, in either direction
    void clampCenter();  // the picture stays in view; smaller than the view: centered
    void updateCursor();
    QPointF toImage(QPointF widgetPos) const;

    QImage m_image;
    double m_scale = 1.0;
    bool m_fit = true;
    QPointF m_center;  // image px at the widget's center
    bool m_dragging = false;
    QPointF m_dragFrom;
};
