// Navigator: slide thumbnail with the current view outlined; click or drag
// to move the view.
#pragma once

#include <QImage>
#include <QRectF>
#include <QWidget>

class Navigator : public QWidget {
    Q_OBJECT
public:
    explicit Navigator(QWidget* parent = nullptr);
    void setThumbnail(const QImage& img, QSizeF slideSize);
    void clear();
    // Visible region of the slide, in level-0 pixels.
    void setViewRect(const QRectF& r);
    QSize sizeHint() const override { return {260, 260}; }

signals:
    void navigate(double x, double y);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;

private:
    QRectF imageRect() const;
    void emitAt(QPointF p);

    QImage m_img;
    QSizeF m_slideSize;
    QRectF m_view;
};
