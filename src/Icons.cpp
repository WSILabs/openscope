#include "Icons.h"

#include <QApplication>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QSvgRenderer>

#include <algorithm>
#include <cmath>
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
        // Tint like CSS currentColor. The tint is part of the cache key, so
        // icons follow a switch between light and dark.
        const QPalette pal = QApplication::palette();
        const QColor c = mode == QIcon::Disabled ? pal.color(QPalette::Disabled, QPalette::ButtonText)
                       : mode == QIcon::Selected ? pal.color(QPalette::HighlightedText)
                                                 : pal.color(QPalette::ButtonText);
        const QString key = QStringLiteral("%1x%2/%3/%4/%5").arg(px.width()).arg(px.height()).arg(int(mode)).arg(scale).arg(c.rgba());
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

void paintFaIcon(QPainter* p, const QRectF& rect, const QString& name, const QBrush& brush) {
    const qreal dpr = p->device() ? p->device()->devicePixelRatioF() : 1.0;
    const QSize px = (rect.size() * dpr).toSize();
    if (px.isEmpty()) return;
    QImage img(px, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    {
        QSvgRenderer svg(QStringLiteral(":/icons/%1.svg").arg(name));
        QSizeF s = svg.defaultSize();
        s.scale(px, Qt::KeepAspectRatio);
        QPainter ip(&img);
        ip.setRenderHint(QPainter::Antialiasing);
        svg.render(&ip, QRectF(QPointF((px.width() - s.width()) / 2, (px.height() - s.height()) / 2), s));
        ip.setCompositionMode(QPainter::CompositionMode_SourceIn);
        ip.scale(dpr, dpr);  // the brush is in the caller's units, from the icon's top left
        ip.fillRect(QRectF(QPointF(), rect.size()), brush);
    }
    img.setDevicePixelRatio(dpr);
    p->drawImage(rect.topLeft(), img);
}

QIcon themeIcon(bool dark) {
    // Drawn rather than from Font Awesome: a sun for light, a crescent moon
    // for dark, in the palette's text color, at the size asked for.
    class Engine : public QIconEngine {
    public:
        explicit Engine(bool dark) : m_dark(dark) {}
        QIconEngine* clone() const override { return new Engine(m_dark); }
        void paint(QPainter* p, const QRect& rect, QIcon::Mode mode, QIcon::State) override {
            const QPalette pal = QApplication::palette();
            const QColor c = mode == QIcon::Disabled ? pal.color(QPalette::Disabled, QPalette::ButtonText) : pal.color(QPalette::ButtonText);
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            const QRectF r = QRectF(rect).adjusted(1, 1, -1, -1);
            const QPointF ctr = r.center();
            const double R = std::min(r.width(), r.height()) / 2;
            if (m_dark) {  // crescent: a disc less an offset disc
                QPainterPath disc, bite;
                disc.addEllipse(ctr, R * 0.8, R * 0.8);
                bite.addEllipse(ctr + QPointF(R * 0.45, -R * 0.35), R * 0.7, R * 0.7);
                p->fillPath(disc.subtracted(bite), c);
            } else {  // sun: a disc and eight rays
                p->setPen(Qt::NoPen);
                p->setBrush(c);
                p->drawEllipse(ctr, R * 0.42, R * 0.42);
                p->setPen(QPen(c, std::max(1.2, R * 0.16), Qt::SolidLine, Qt::RoundCap));
                for (int i = 0; i < 8; ++i) {
                    const double a = i * 3.14159265358979 / 4;
                    const QPointF d(std::cos(a), std::sin(a));
                    p->drawLine(ctr + d * R * 0.62, ctr + d * R * 0.92);
                }
            }
            p->restore();
        }
        QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
            QPixmap pm(size);
            pm.fill(Qt::transparent);
            QPainter p(&pm);
            paint(&p, QRect(QPoint(), size), mode, state);
            return pm;
        }

    private:
        bool m_dark;
    };
    return QIcon(new Engine(dark));
}
