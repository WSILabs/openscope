#include "Icons.h"

#include <QApplication>
#include <QHash>
#include <QIconEngine>
#include <QLinearGradient>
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

namespace {
// ISO 8578 (DIN) magnification color code, as engraved on objectives.
QColor objectiveBand(double m) {
    if (m < 1.75) return QColor(25, 25, 25);       // 1-1.5x black
    if (m < 3) return QColor(140, 80, 40);         // 2-2.5x brown
    if (m < 7) return QColor(215, 40, 40);         // 4-5x red
    if (m < 14) return QColor(245, 205, 30);       // 10x yellow
    if (m < 22.5) return QColor(40, 165, 70);      // 16-20x green
    if (m < 36) return QColor(40, 190, 190);       // 25-32x turquoise
    if (m < 55) return QColor(110, 180, 240);      // 40-50x light blue
    if (m < 80) return QColor(30, 70, 190);        // 60-63x cobalt blue
    return QColor(250, 250, 250);                  // 100x white
}

class ObjectiveEngine : public QIconEngine {
public:
    explicit ObjectiveEngine(double m) : m_mag(m) {}
    QIconEngine* clone() const override { return new ObjectiveEngine(m_mag); }

    void paint(QPainter* p, const QRect& rect, QIcon::Mode mode, QIcon::State) override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (mode == QIcon::Disabled) p->setOpacity(0.35);
        // Upright, filling the height: thread, barrel (with the band near its
        // foot), then the nose tapering to the front lens.
        const double h = rect.height(), w = h * 0.74;
        const double x0 = rect.left() + (rect.width() - w) / 2, y0 = rect.top();
        auto X = [&](double f) { return x0 + f * w; };
        auto Y = [&](double f) { return y0 + f * h; };
        const QColor edge(70, 70, 75);
        const QPen pen(edge, std::max(0.8, h / 22.0));
        QLinearGradient metal(X(0), 0, X(1), 0);  // brushed metal, lit from the front
        metal.setColorAt(0, QColor(150, 152, 158));
        metal.setColorAt(0.45, QColor(235, 236, 240));
        metal.setColorAt(1, QColor(130, 132, 138));
        p->setPen(pen);
        // Thread.
        p->setBrush(QColor(175, 160, 120));
        p->drawRect(QRectF(QPointF(X(0.24), Y(0.02)), QPointF(X(0.76), Y(0.13))));
        // Barrel.
        p->setBrush(metal);
        const QRectF barrel(QPointF(X(0.04), Y(0.13)), QPointF(X(0.96), Y(0.64)));
        p->drawRoundedRect(barrel, w * 0.06, w * 0.06);
        // The color band.
        QColor band = objectiveBand(m_mag);
        p->setBrush(band);
        p->drawRect(QRectF(QPointF(X(0.04), Y(0.38)), QPointF(X(0.96), Y(0.60))));
        // Nose, then the front lens.
        p->setBrush(metal);
        const QPointF nose[] = {QPointF(X(0.08), Y(0.64)), QPointF(X(0.92), Y(0.64)), QPointF(X(0.70), Y(0.90)),
                                QPointF(X(0.30), Y(0.90))};
        p->drawPolygon(nose, 4);
        p->setBrush(QColor(60, 75, 95));
        p->drawRect(QRectF(QPointF(X(0.33), Y(0.90)), QPointF(X(0.67), Y(0.98))));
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
    double m_mag;
};
}  // namespace

QIcon objectiveIcon(double magnification) {
    return QIcon(new ObjectiveEngine(magnification));
}
