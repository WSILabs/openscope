#include "Navigator.h"

#include <QMouseEvent>
#include <QPainter>

#include <algorithm>

Navigator::Navigator(QWidget* parent) : QWidget(parent) {
    setMinimumSize(160, 120);
    setCursor(Qt::PointingHandCursor);
}

void Navigator::setThumbnail(const QImage& img, QSizeF slideSize) {
    m_img = img;
    m_slideSize = slideSize;
    update();
}

void Navigator::clear() {
    m_img = {};
    m_slideSize = {};
    update();
}

void Navigator::setViewRect(const QRectF& r) {
    m_view = r;
    update();
}

QRectF Navigator::imageRect() const {
    if (m_img.isNull()) return {};
    QSizeF s = m_img.size();
    s.scale(QSizeF(size()).shrunkBy(QMarginsF(6, 6, 6, 6)), Qt::KeepAspectRatio);
    return QRectF(QPointF((width() - s.width()) / 2, (height() - s.height()) / 2), s);
}

void Navigator::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), palette().window());
    if (m_img.isNull()) {
        p.drawText(rect(), Qt::AlignCenter, m_slideSize.isEmpty() ? tr("No slide") : tr("Loading…"));
        return;
    }
    const QRectF r = imageRect();
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(r, m_img);
    if (!m_slideSize.isEmpty() && !m_view.isEmpty()) {
        const double kx = r.width() / m_slideSize.width(), ky = r.height() / m_slideSize.height();
        QRectF v(r.left() + m_view.left() * kx, r.top() + m_view.top() * ky, m_view.width() * kx, m_view.height() * ky);
        p.setClipRect(r);
        p.setPen(QPen(QColor(40, 200, 90), 2));
        p.setBrush(Qt::NoBrush);
        p.drawRect(v);
    }
}

void Navigator::emitAt(QPointF pos) {
    const QRectF r = imageRect();
    if (r.isEmpty() || m_slideSize.isEmpty()) return;
    const double nx = std::clamp((pos.x() - r.left()) / r.width(), 0.0, 1.0);
    const double ny = std::clamp((pos.y() - r.top()) / r.height(), 0.0, 1.0);
    emit navigate(nx * m_slideSize.width(), ny * m_slideSize.height());
}

void Navigator::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) emitAt(e->position());
}

void Navigator::mouseMoveEvent(QMouseEvent* e) {
    if (e->buttons() & Qt::LeftButton) emitAt(e->position());
}
