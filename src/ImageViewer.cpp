#include "ImageViewer.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

#include "Icons.h"

ImageViewer::ImageViewer(QWidget* parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(120, 90);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setToolTip(tr("Scroll to zoom, drag to pan; double-click: fit or 100%"));
}

void ImageViewer::setImage(const QImage& image) {
    m_image = image;
    fit();
}

double ImageViewer::fitScale() const {
    if (m_image.isNull() || width() <= 0 || height() <= 0) return 1.0;
    return std::min(double(width()) / m_image.width(), double(height()) / m_image.height());
}

// Down to half the fitted size (or 100%, if the picture is small), so a
// fitted picture can still be made smaller, but not lost.
double ImageViewer::minScale() const { return std::min(fitScale(), 1.0 / devicePixelRatioF()) / 2; }

void ImageViewer::zoomTo(double scale, QPointF anchor) {
    if (m_image.isNull()) return;
    scale = std::clamp(scale, minScale(), maxScale());
    if (anchor.x() < 0) anchor = QPointF(width() / 2.0, height() / 2.0);
    // The image point under the anchor stays there.
    const QPointF under = toImage(anchor);
    m_scale = scale;
    m_center = under - (anchor - QPointF(width() / 2.0, height() / 2.0)) / m_scale;
    m_fit = false;
    clampCenter();
    updateCursor();
    update();
    emit zoomChanged(m_scale);
}

void ImageViewer::zoomBy(double factor, QPointF anchor) { zoomTo(m_scale * factor, anchor); }

void ImageViewer::fit() {
    m_fit = true;
    m_scale = fitScale();
    m_center = QPointF(m_image.width() / 2.0, m_image.height() / 2.0);
    updateCursor();
    update();
    emit zoomChanged(m_scale);
}

// One image pixel per device pixel (with display scaling, a logical px is
// more than one).
void ImageViewer::actualSize() { zoomTo(1.0 / devicePixelRatioF()); }

QPointF ImageViewer::toImage(QPointF p) const { return m_center + (p - QPointF(width() / 2.0, height() / 2.0)) / m_scale; }

void ImageViewer::clampCenter() {
    const double halfW = width() / 2.0 / m_scale, halfH = height() / 2.0 / m_scale;
    const double w = m_image.width(), h = m_image.height();
    m_center.setX(2 * halfW >= w ? w / 2 : std::clamp(m_center.x(), halfW, w - halfW));
    m_center.setY(2 * halfH >= h ? h / 2 : std::clamp(m_center.y(), halfH, h - halfH));
}

bool ImageViewer::pannable() const {
    return m_image.width() * m_scale > width() + 0.5 || m_image.height() * m_scale > height() + 0.5;
}

void ImageViewer::updateCursor() {
    setCursor(m_dragging && pannable() ? Qt::ClosedHandCursor : pannable() ? Qt::OpenHandCursor : Qt::ArrowCursor);
}

void ImageViewer::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), palette().color(QPalette::Dark));
    if (m_image.isNull()) return;
    // Smooth when shrinking or slightly enlarging; past 2x, the image's own
    // pixels, as squares.
    p.setRenderHint(QPainter::SmoothPixmapTransform, m_scale < 2.0);
    const QPointF topLeft = QPointF(width() / 2.0, height() / 2.0) - m_center * m_scale;
    const QRectF target(topLeft, QSizeF(m_image.width() * m_scale, m_image.height() * m_scale));
    // Just the part in view (a big macro at 16x would be huge otherwise).
    const QRectF visible = target.intersected(QRectF(rect()));
    if (visible.isEmpty()) return;
    const QRectF source((visible.topLeft() - topLeft) / m_scale, visible.size() / m_scale);
    p.drawImage(visible, m_image, source);
}

void ImageViewer::resizeEvent(QResizeEvent*) {
    if (m_fit) {
        m_scale = fitScale();
        m_center = QPointF(m_image.width() / 2.0, m_image.height() / 2.0);
        emit zoomChanged(m_scale);
    } else {
        clampCenter();
    }
    updateCursor();
}

void ImageViewer::wheelEvent(QWheelEvent* e) {
    const double steps = e->angleDelta().y() / 120.0;
    if (steps == 0) return;
    zoomBy(std::pow(1.25, steps), e->position());
    e->accept();
}

void ImageViewer::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    m_dragging = true;
    m_dragFrom = e->position();
    updateCursor();
}

void ImageViewer::mouseMoveEvent(QMouseEvent* e) {
    if (!m_dragging || !pannable()) return;
    const QPointF d = e->position() - m_dragFrom;
    m_dragFrom = e->position();
    m_center -= d / m_scale;
    m_fit = false;
    clampCenter();
    update();
}

void ImageViewer::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    m_dragging = false;
    updateCursor();
}

void ImageViewer::mouseDoubleClickEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    // Fitted (or near it): 100% about the pointer; else back to fitted.
    if (m_fit || std::abs(m_scale - fitScale()) < 1e-6) zoomTo(1.0 / devicePixelRatioF(), e->position());
    else fit();
}

void ImageViewer::keyPressEvent(QKeyEvent* e) {
    switch (e->key()) {
    case Qt::Key_Plus:
    case Qt::Key_Equal: zoomBy(1.25); break;
    case Qt::Key_Minus: zoomBy(0.8); break;
    case Qt::Key_0: fit(); break;
    case Qt::Key_1: actualSize(); break;
    default: QWidget::keyPressEvent(e); return;
    }
    e->accept();
}

QWidget* ImageViewer::withControls(ImageViewer* viewer, const QString& caption, QWidget* parent) {
    auto* page = new QWidget(parent);
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(0, 0, 0, 0);
    auto* text = new QLabel(caption);
    auto button = [page](const QString& label, const QIcon& icon, const QString& tip) {
        auto* b = new QToolButton(page);
        b->setText(label);
        if (!icon.isNull()) b->setIcon(icon);
        b->setToolButtonStyle(icon.isNull() ? Qt::ToolButtonTextOnly : Qt::ToolButtonIconOnly);
        b->setToolTip(tip);
        b->setAutoRaise(true);
        return b;
    };
    QToolButton* out = button(tr("Zoom Out"), faIcon(QStringLiteral("magnifying-glass-minus")), tr("Zoom out (-)"));
    QToolButton* in = button(tr("Zoom In"), faIcon(QStringLiteral("magnifying-glass-plus")), tr("Zoom in (+)"));
    QToolButton* fitBtn = button(tr("Fit"), QIcon(), tr("The whole picture (0)"));
    QToolButton* actual = button(tr("Actual Size"), QIcon(), tr("100%: one image pixel per screen pixel (1)"));
    out->setObjectName("zoomOut");
    in->setObjectName("zoomIn");
    fitBtn->setObjectName("fit");
    actual->setObjectName("actualSize");
    auto* zoom = new QLabel(page);
    zoom->setObjectName("zoom");
    zoom->setMinimumWidth(zoom->fontMetrics().horizontalAdvance(QStringLiteral("1600%")) + 8);
    zoom->setAlignment(Qt::AlignCenter);
    bar->addWidget(text, 1);
    bar->addWidget(out);
    bar->addWidget(zoom);
    bar->addWidget(in);
    bar->addWidget(fitBtn);
    bar->addWidget(actual);
    QObject::connect(out, &QToolButton::clicked, viewer, [viewer] { viewer->zoomBy(0.8); });
    QObject::connect(in, &QToolButton::clicked, viewer, [viewer] { viewer->zoomBy(1.25); });
    QObject::connect(fitBtn, &QToolButton::clicked, viewer, &ImageViewer::fit);
    QObject::connect(actual, &QToolButton::clicked, viewer, &ImageViewer::actualSize);
    auto show = [zoom, fitBtn, viewer](double s) {
        s *= viewer->devicePixelRatioF();  // as image px per screen px
        zoom->setText(QLocale().toString(s * 100, 'f', s < 0.1 ? 1 : 0) + QLatin1Char('%'));
        fitBtn->setEnabled(!viewer->fitted());
    };
    QObject::connect(viewer, &ImageViewer::zoomChanged, zoom, show);
    show(viewer->scale());
    auto* l = new QVBoxLayout(page);
    l->addWidget(viewer, 1);
    l->addLayout(bar);
    return page;
}
