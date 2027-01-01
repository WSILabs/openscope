// OpenScope: a native whole-slide-image viewer.
//
// usage: openscope [slide] [--view x,y,scale] [--icc] [--channels N]
//                     [--bench tour|pan] [--out results.json] [--novsync] [--canvas WxH|full]
#include <QApplication>
#include <QCommandLineParser>
#include <QPainter>
#include <QProxyStyle>
#include <QSettings>
#include <QStyleHints>
#include <QStyleOptionToolButton>
#include <QTimer>

#include <cstdio>
#include <memory>

#include "Annotations.h"
#include "AppPaths.h"
#include "Bench.h"
#include "CrashHandler.h"
#include "MainWindow.h"
#include "Slide.h"
#include "SlideView.h"

namespace {

// The Windows 11 style fills a checked tool button (the current annotation
// tool, a shown panel) with the accent color but leaves the icon in the
// ordinary text color: black on blue in light mode. Draw checked buttons'
// icons in black or white, whichever stands out from the fill.
class CheckedIconStyle : public QProxyStyle {
public:
    void drawComplexControl(ComplexControl cc, const QStyleOptionComplex* opt, QPainter* p,
                            const QWidget* w) const override {
        const auto* tb = qstyleoption_cast<const QStyleOptionToolButton*>(opt);
        if (cc == CC_ToolButton && tb && (tb->state & State_On) && (tb->state & State_Enabled) && !tb->icon.isNull()) {
            QStyleOptionToolButton o(*tb);
            const qreal dpr = w ? w->devicePixelRatioF() : 1.0;
            // Black or white, whichever stands out more from the fill.
            const QColor fill = QApplication::palette().color(QPalette::Accent);
            const QColor ink = fill.lightnessF() > 0.6 ? Qt::black : Qt::white;
            QPixmap px = tb->icon.pixmap(tb->iconSize, dpr, QIcon::Normal, QIcon::On);
            {
                QPainter ip(&px);
                ip.setCompositionMode(QPainter::CompositionMode_SourceIn);
                ip.fillRect(px.rect(), ink);
            }
            QIcon icon;
            for (QIcon::Mode m : {QIcon::Normal, QIcon::Active, QIcon::Selected})
                for (QIcon::State s : {QIcon::Off, QIcon::On}) icon.addPixmap(px, m, s);
            o.icon = icon;
            QProxyStyle::drawComplexControl(cc, &o, p, w);
            return;
        }
        QProxyStyle::drawComplexControl(cc, opt, p, w);
    }
};

}  // namespace

int main(int argc, char** argv) {
    installCrashHandler();
    QApplication app(argc, argv);
    QApplication::setStyle(new CheckedIconStyle);  // wraps the platform style
    QApplication::setApplicationName(QStringLiteral("OpenScope"));
    QApplication::setOrganizationName(QStringLiteral("WSILabs"));
    QApplication::setApplicationVersion(QStringLiteral(OPENSCOPE_VERSION));
    apppaths::init();  // portable mode: settings and data in data\ beside the exe
    if (apppaths::portable()) setCrashLogDir(apppaths::dataDir().toStdWString());

    QCommandLineParser cli;
    cli.setApplicationDescription(QStringLiteral("OpenScope whole-slide image viewer"));
    cli.addHelpOption();
    cli.addVersionOption();
    cli.addPositionalArgument(QStringLiteral("slide"), QStringLiteral("Slide to open"));
    QCommandLineOption benchOpt(QStringLiteral("bench"), QStringLiteral("Run a benchmark: tour or pan"), QStringLiteral("kind"));
    QCommandLineOption outOpt(QStringLiteral("out"), QStringLiteral("Write benchmark JSON to a file"), QStringLiteral("path"));
    QCommandLineOption viewOpt(QStringLiteral("view"), QStringLiteral("Initial view: x,y as fractions of the slide, and scale"), QStringLiteral("x,y,scale"));
    QCommandLineOption iccOpt(QStringLiteral("icc"), QStringLiteral("Start with ICC color management on"));
    QCommandLineOption annOpt(QStringLiteral("annotations"), QStringLiteral("Load a GeoJSON/wsi-viewer file, or N synthetic polygons"), QStringLiteral("file|N"));
    QCommandLineOption chanOpt(QStringLiteral("channels"), QStringLiteral("Fluorescence: show only the first N channels (benchmarks)"), QStringLiteral("N"));
    QCommandLineOption noVsyncOpt(QStringLiteral("novsync"), QStringLiteral("Benchmarks: don't wait for vsync (frame-time headroom)"));
    QCommandLineOption canvasOpt(QStringLiteral("canvas"),
                                 QStringLiteral("Benchmarks: the canvas, WxH logical px (default 1380x790), or full (full screen)"),
                                 QStringLiteral("WxH|full"));
    cli.addOptions({benchOpt, outOpt, viewOpt, iccOpt, annOpt, chanOpt, noVsyncOpt, canvasOpt});
    cli.process(app);

    const QStringList pos = cli.positionalArguments();
    const QString slide = pos.isEmpty() ? QString() : pos.first();
    const QString bench = cli.value(benchOpt);
    if (!bench.isEmpty() && bench != QLatin1String("tour") && bench != QLatin1String("pan")) {
        std::fprintf(stderr, "--bench tour|pan\n");
        return 2;
    }
    if (!bench.isEmpty() && slide.isEmpty()) {
        std::fprintf(stderr, "--bench needs a slide\n");
        return 2;
    }
    // Same logical canvas as the web and Rust benchmarks unless --canvas.
    QSize benchCanvas(1380, 790);
    const QString canvasArg = cli.value(canvasOpt);
    if (canvasArg == QLatin1String("full")) {
        benchCanvas = QSize();
    } else if (!canvasArg.isEmpty()) {
        const QStringList wh = canvasArg.split(QLatin1Char('x'));
        benchCanvas = wh.size() == 2 ? QSize(wh[0].toInt(), wh[1].toInt()) : QSize();
        if (benchCanvas.width() < 64 || benchCanvas.height() < 64) {
            std::fprintf(stderr, "--canvas WxH|full\n");
            return 2;
        }
    }

    // Light or dark as chosen last (the switch at the menu bar's right end),
    // else the system's.
    const QString scheme = QSettings().value("view/colorScheme").toString();
    if (scheme == QLatin1String("dark")) QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
    else if (scheme == QLatin1String("light")) QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Light);

    // DICOM frame indexes kept on disk (Preferences), so a slide without an
    // offset table is walked once, not at every open. Not for benchmarks:
    // their timings stay comparable with earlier runs.
    if (bench.isEmpty() && QSettings().value("slides/dicomIndexCache", true).toBool()) {
        QString err;
        if (!Slide::setIndexCacheOnDisk(true, &err))
            std::fprintf(stderr, "DICOM index cache: %s\n", qPrintable(err));
    }

    MainWindow w;
    // Color management as left last time; benchmarks start with it off
    // unless --icc asks (which isn't saved).
    if (cli.isSet(iccOpt)) w.setColorManagementForRun(true);
    else if (bench.isEmpty() && QSettings().value("view/colorManagement", false).toBool()) w.setColorManagement(true);
    std::unique_ptr<Bench> runner;
    if (!bench.isEmpty()) {
        // GPU time per frame; and --novsync before the view first shows
        // (its swapchain is made then).
        w.view()->setFrameTiming(true);
        if (cli.isSet(noVsyncOpt)) w.view()->setVSync(false);
        w.setBenchLayout(benchCanvas);
        if (benchCanvas.isValid()) w.show();
        else w.showFullScreen();
    } else if (w.restoreLayout()) {
        w.show();  // as it was left (maximized or not)
    } else {
        w.showMaximized();
    }
    if (bench.isEmpty()) w.restoreSession();  // when Preferences > Slides > Reopen is on

    // Benchmarks neither load nor save the slide's annotations: only what
    // --annotations gives is drawn.
    if (!bench.isEmpty()) w.setAutosave(false);
    if (!slide.isEmpty()) {
        QString err;
        // In the background, unless what follows needs the slide at once.
        const bool now = !bench.isEmpty() || cli.isSet(annOpt) || cli.isSet(chanOpt) || cli.isSet(viewOpt);
        if (!now) w.openSlide(slide);
        else if (!w.openSlideNow(slide, bench.isEmpty() ? nullptr : &err)) {
            if (!bench.isEmpty()) {
                std::fprintf(stderr, "%s\n", qPrintable(err));
                return 1;
            }
        } else {
          if (cli.isSet(annOpt)) {
            bool isNum = false;
            const int n = cli.value(annOpt).toInt(&isNum);
            QString aerr;
            if (isNum) {
                w.setAutosave(false);  // test data: don't keep it with the slide
                w.annotations()->addSynthetic(n, QRectF(QPointF(0, 0), w.view()->slide()->size()));
            }

            else if (!w.annotations()->importFile(cli.value(annOpt), &aerr)) std::fprintf(stderr, "annotations: %s\n", qPrintable(aerr));
          }
          if (cli.isSet(chanOpt) && w.view()->slide()->isFluorescence()) {
            const int n = cli.value(chanOpt).toInt();
            Slide* s = w.view()->slide();
            std::vector<ChannelDisplay> d = s->display();
            for (size_t i = 0; i < d.size(); ++i) d[i].visible = int(i) < n;
            s->setDisplay(d, s->combine());
            w.view()->channelsChanged();
          }
          if (cli.isSet(viewOpt)) {
            const QStringList v = cli.value(viewOpt).split(QLatin1Char(','));
            if (v.size() == 3) {
                const QSizeF s = w.view()->slide()->size();
                const Viewport vp{v[0].toDouble() * s.width(), v[1].toDouble() * s.height(), v[2].toDouble()};
                // After the first layout pass, so fit-to-window doesn't override it.
                QTimer::singleShot(0, &w, [&w, vp] { w.view()->setViewport(vp); });
            }
          }
        }
        if (!bench.isEmpty()) {
            runner = std::make_unique<Bench>(w.view(), bench == QLatin1String("tour") ? Bench::Tour : Bench::Pan, cli.value(outOpt));
            runner->extra[QStringLiteral("annotations")] = double(w.annotations()->featureCount());
            runner->extra[QStringLiteral("channelsShown")] = double(w.view()->shownChannels());
            Bench* b = runner.get();
            w.view()->onFrame = [b] { b->step(); };
        }
    }
    return app.exec();
}
