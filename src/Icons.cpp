#include "Icons.h"

#include <QApplication>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPalette>
#include <QSvgRenderer>

#include <algorithm>
#include <memory>

namespace {

class FaIconEngine : public QIconEngine {
public:
    FaIconEngine(QString name, bool minus) : m_name(std::move(name)), m_minus(minus) {}

    QIconEngine* clone() const override { return new FaIconEngine(m_name, m_minus); }

    void paint(QPainter* p, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        const qreal dpr = p->device() ? p->device()->devicePixelRatioF() : 1.0;
        p->drawPixmap(rect, scaledPixmap(rect.size(), mode, state, dpr));
    }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        return scaledPixmap(size, mode, state, 1.0);
    }

    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State, qreal scale) override {
        const QSize px = (QSizeF(size) * scale).toSize();
        if (px.isEmpty()) return {};
        const QString key = QStringLiteral("%1x%2/%3/%4").arg(px.width()).arg(px.height()).arg(int(mode)).arg(scale);
        if (auto it = m_cache.constFind(key); it != m_cache.cend()) return *it;
        QImage img(px, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        {
            QSvgRenderer svg(QStringLiteral(":/icons/%1.svg").arg(m_name));
            // Font Awesome glyphs are 512 high with varying widths: fit, centered.
            QSizeF s = svg.defaultSize();
            s.scale(px, Qt::KeepAspectRatio);
            if (m_minus) s *= 0.85;  // room for the badge
            const QRectF target(QPointF(m_minus ? px.width() - s.width() : (px.width() - s.width()) / 2,
                                        m_minus ? 0 : (px.height() - s.height()) / 2),
                                s);
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing);
            svg.render(&p, target);
            // Tint like CSS currentColor.
            const QPalette pal = QApplication::palette();
            const QColor c = mode == QIcon::Disabled ? pal.color(QPalette::Disabled, QPalette::ButtonText)
                           : mode == QIcon::Selected ? pal.color(QPalette::HighlightedText)
                                                     : pal.color(QPalette::ButtonText);
            p.setCompositionMode(QPainter::CompositionMode_SourceIn);
            p.fillRect(img.rect(), c);
            if (m_minus) {
                // A minus in a cleared circle at the bottom left.
                const double d = px.height() * 0.5;
                const QRectF badge(0, px.height() - d, d, d);
                p.setCompositionMode(QPainter::CompositionMode_Clear);
                p.setPen(Qt::NoPen);
                p.setBrush(Qt::black);
                p.drawEllipse(badge.adjusted(-d * 0.12, -d * 0.12, d * 0.12, d * 0.12));
                p.setCompositionMode(QPainter::CompositionMode_SourceOver);
                p.setBrush(c);
                p.drawEllipse(badge);
                p.setCompositionMode(QPainter::CompositionMode_Clear);
                const double bar = std::max(1.0, d * 0.18);
                p.drawRect(QRectF(badge.left() + d * 0.22, badge.center().y() - bar / 2, d * 0.56, bar));
            }
        }
        QPixmap pm = QPixmap::fromImage(std::move(img));
        pm.setDevicePixelRatio(scale);
        m_cache.insert(key, pm);
        return pm;
    }

private:
    QString m_name;
    bool m_minus;
    QHash<QString, QPixmap> m_cache;
};

}  // namespace

QIcon faIcon(const QString& name, bool minus) {
    return QIcon(new FaIconEngine(name, minus));
}
