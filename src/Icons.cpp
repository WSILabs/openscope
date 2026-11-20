#include "Icons.h"

#include <QApplication>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPalette>
#include <QSvgRenderer>

#include <memory>

namespace {

class FaIconEngine : public QIconEngine {
public:
    explicit FaIconEngine(QString name) : m_name(std::move(name)) {}

    QIconEngine* clone() const override { return new FaIconEngine(m_name); }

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
            // Font Awesome glyphs are 512 high with varying widths: fit, centred.
            QSizeF s = svg.defaultSize();
            s.scale(px, Qt::KeepAspectRatio);
            const QRectF target(QPointF((px.width() - s.width()) / 2, (px.height() - s.height()) / 2), s);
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
        }
        QPixmap pm = QPixmap::fromImage(std::move(img));
        pm.setDevicePixelRatio(scale);
        m_cache.insert(key, pm);
        return pm;
    }

private:
    QString m_name;
    QHash<QString, QPixmap> m_cache;
};

}  // namespace

QIcon faIcon(const QString& name) {
    return QIcon(new FaIconEngine(name));
}
