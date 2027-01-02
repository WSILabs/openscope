#include "AboutDialog.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSysInfo>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

#include <onnxruntime_c_api.h>
#include <wsireader.h>

#include "AppPaths.h"
#include "Autosave.h"
#include "Sam.h"

namespace {

QString wsireaderVersion() {
    char buf[64] = {};
    size_t n = 0;
    if (wr_library_version(buf, sizeof buf, &n) != WR_OK) return QCoreApplication::translate("AboutDialog", "unknown");
    int32_t major = 0, minor = 0;
    QString v = QString::fromUtf8(buf, int(qMin(n, sizeof buf)));
    if (wr_api_version(&major, &minor) == WR_OK) v += QCoreApplication::translate("AboutDialog", " (C API %1.%2)").arg(major).arg(minor);
    return v;
}

// A path that opens in Explorer when clicked (folders and files that exist).
QString pathLink(const QString& path) {
    const QString shown = QDir::toNativeSeparators(path).toHtmlEscaped();
    if (!QFileInfo::exists(path)) return shown;
    return QStringLiteral("<a href=\"%1\">%2</a>").arg(QUrl::fromLocalFile(path).toString().toHtmlEscaped(), shown);
}

}  // namespace

QString AboutDialog::linkify(const QString& text, const QString& appDir) {
    // Web addresses, and LICENSES\... paths that exist beside the exe (a
    // release); trailing punctuation stays outside the link.
    static const QRegularExpression re(QStringLiteral(R"re((https?://[^\s<>()"]+[^\s<>()".,;:])|(LICENSES\\[\w.\-\\]*[\w\\]))re"));
    QString html;
    qsizetype last = 0;
    for (auto it = re.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        html += text.mid(last, m.capturedStart() - last).toHtmlEscaped();
        const QString hit = m.captured();
        QString url;
        if (m.capturedLength(1)) {
            url = hit;
        } else {
            const QString path = QDir(appDir).filePath(QString(hit).replace(QLatin1Char('\\'), QLatin1Char('/')));  // on any OS
            if (QFileInfo::exists(path)) url = QUrl::fromLocalFile(path).toString();
        }
        html += url.isEmpty() ? hit.toHtmlEscaped() : QStringLiteral("<a href=\"%1\">%2</a>").arg(url.toHtmlEscaped(), hit.toHtmlEscaped());
        last = m.capturedEnd();
    }
    html += text.mid(last).toHtmlEscaped();
    return QStringLiteral("<pre>") + html + QStringLiteral("</pre>");
}

AboutDialog::AboutDialog(const QString& graphics, QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("About OpenScope"));

    // What it's built on, and where things are kept.
    QSettings settings;
    const QString settingsWhere = settings.format() == QSettings::IniFormat
                                      ? settings.fileName()
                                      : QStringLiteral("HKEY_CURRENT_USER\\Software\\%1\\%2").arg(QCoreApplication::organizationName(),
                                                                                                    QCoreApplication::applicationName());
    m_details = {
        {tr("Version"), QCoreApplication::applicationVersion().isEmpty() ? tr("(not set)") : QCoreApplication::applicationVersion()},
        {tr("Qt"), QString::fromLatin1(qVersion())},
        {tr("libwsireader"), wsireaderVersion()},
        {tr("ONNX Runtime"), QString::fromLatin1(OrtGetApiBase()->GetVersionString())},
        {tr("wsiannotations"), QStringLiteral(OPENSCOPE_WSIANNOTATIONS_VERSION)},
        {tr("Label orientation model"), tr("PP-LCNet_x1_0_doc_ori (built in)")},
        {tr("Smart outline model"), sam::available() ? tr("MobileSAM") : tr("MobileSAM (not installed)")},
        {tr("Graphics"), graphics.isEmpty() ? tr("not started yet") : graphics},
        {tr("System"), QSysInfo::prettyProductName() + QStringLiteral(" (") + QSysInfo::currentCpuArchitecture() + QLatin1Char(')')},
        {tr("Settings"), QDir::toNativeSeparators(settingsWhere)},
        {tr("Annotations"), QDir::toNativeSeparators(autosave::folder())},
    };

    // Title: the icon beside the name, version and purpose.
    auto* icon = new QLabel;
    icon->setPixmap(QIcon(QStringLiteral(":/app/openscope.svg")).pixmap(96, 96));
    icon->setAlignment(Qt::AlignTop);
    auto* title = new QLabel(QStringLiteral("<span style=\"font-size:20pt; font-weight:600\">OpenScope</span><br>%1<br>%2")
                                 .arg(tr("Version %1").arg(QCoreApplication::applicationVersion().isEmpty()
                                                               ? tr("(development)")
                                                               : QCoreApplication::applicationVersion().toHtmlEscaped()),
                                      tr("Whole-slide image viewer by WSILabs")));
    title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* head = new QHBoxLayout;
    head->addWidget(icon);
    head->addSpacing(12);
    head->addWidget(title, 1);

    auto* form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignRight);
    for (int i = 1; i < m_details.size(); ++i) {  // the version is in the title
        const auto& [name, value] = m_details[i];
        const bool path = i >= m_details.size() - 2 && !value.startsWith(QLatin1String("HKEY_"));
        auto* v = new QLabel(path ? pathLink(QDir::fromNativeSeparators(value)) : value.toHtmlEscaped());
        v->setTextInteractionFlags(Qt::TextBrowserInteraction);
        v->setWordWrap(true);
        connect(v, &QLabel::linkActivated, this, [](const QString& url) { QDesktopServices::openUrl(QUrl(url)); });
        form->addRow(name + QLatin1Char(':'), v);
    }

    auto* credits = new QLabel(tr("Icons: <a href=\"https://fontawesome.com\">Font Awesome Free</a> by Fonticons, Inc., CC BY 4.0. "
                                  "Third-party components and their licenses are listed in the notices."));
    credits->setWordWrap(true);
    credits->setOpenExternalLinks(true);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QPushButton* notices = buttons->addButton(tr("Third-Party Notices"), QDialogButtonBox::ActionRole);
    notices->setObjectName(QStringLiteral("notices"));
    const QString noticesPath = noticesFile();
    notices->setEnabled(!noticesPath.isEmpty());
    if (noticesPath.isEmpty()) notices->setToolTip(tr("THIRD-PARTY-NOTICES.txt is missing from the program's folder"));
    connect(notices, &QPushButton::clicked, this, [this] { showNotices(this); });
    QPushButton* copy = buttons->addButton(tr("Copy Details"), QDialogButtonBox::ActionRole);
    copy->setObjectName(QStringLiteral("copyDetails"));
    copy->setToolTip(tr("Copy the versions and system above, e.g. for a bug report"));
    connect(copy, &QPushButton::clicked, this, [this, copy] {
        QApplication::clipboard()->setText(detailsText());
        copy->setText(tr("Copied"));
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(head);
    layout->addSpacing(8);
    layout->addLayout(form);
    layout->addSpacing(8);
    layout->addWidget(credits);
    layout->addWidget(buttons);
    setMinimumWidth(560);
}

QString AboutDialog::detailsText() const {
    QStringList lines{QStringLiteral("OpenScope")};
    for (const auto& [name, value] : m_details) lines << QStringLiteral("%1: %2").arg(name, value);
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

void AboutDialog::showNotices(QWidget* parent) {
    QFile f(noticesFile());
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return;
    auto* d = new QDialog(parent);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(tr("Third-Party Notices"));
    auto* text = new QTextBrowser;
    text->setObjectName(QStringLiteral("noticesText"));
    text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    text->setLineWrapMode(QTextEdit::NoWrap);
    text->setOpenLinks(false);  // web links to the browser, files to their app
    connect(text, &QTextBrowser::anchorClicked, d, [](const QUrl& url) { QDesktopServices::openUrl(url); });
    text->setHtml(linkify(QString::fromUtf8(f.readAll()), apppaths::resourceDir()));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, d, &QDialog::reject);
    auto* layout = new QVBoxLayout(d);
    layout->addWidget(text);
    // The license texts themselves, in a release.
    const QString lic = QDir(apppaths::resourceDir()).filePath(QStringLiteral("LICENSES"));
    if (QFileInfo(lic).isDir()) {
        auto* where = new QLabel(tr("The license texts are in %1.").arg(pathLink(lic)));
        connect(where, &QLabel::linkActivated, d, [](const QString& url) { QDesktopServices::openUrl(QUrl(url)); });
        layout->addWidget(where);
    }
    layout->addWidget(buttons);
    d->resize(700, 600);
    d->show();
}

QString AboutDialog::noticesFile() {
    const QString path = QDir(apppaths::resourceDir()).filePath(QStringLiteral("THIRD-PARTY-NOTICES.txt"));
    return QFileInfo::exists(path) ? path : QString();
}

// ---- Quick Reference ---------------------------------------------------------

QuickReferenceDialog::QuickReferenceDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Quick Reference"));
    auto* text = new QTextBrowser;
    text->setObjectName(QStringLiteral("reference"));
    text->setOpenExternalLinks(true);
    text->setHtml(tr(
        "<h3>Viewing</h3>"
        "<p>Drag to pan (flick to coast), wheel to zoom, Home to fit, [ and ] for the 2/4/10/20/40× objectives. "
        "F11: full screen; Shift+F11: viewer only; Esc leaves either. Ctrl+R and Ctrl+Shift+R turn the view.</p>"
        "<h3>Slides</h3>"
        "<p>Open slides with Ctrl+O or drag and drop; Open Folder (Ctrl+Shift+O) adds a folder's slides to the Gallery. "
        "Ctrl+PgDn / Ctrl+PgUp step through the open slides, Ctrl+W closes one and Ctrl+Shift+W all. "
        "Preferences (Ctrl+,) has inertia, smooth zoom and wheel direction.</p>"
        "<h3>Annotation tools</h3>"
        "<p>Pick a tool on the left toolbar (V P L A G R C F B, or 1–9; M and O for box and lasso select); the middle button always pans. "
        "Hold or right-click a tool for its versions; pressing its key again cycles them. Settings for the current tool are on the tool options bar.</p>"
        "<p><b>Polygon:</b> click vertices; double-click, Enter or click the first vertex to finish; Backspace removes the last vertex.</p>"
        "<p><b>Area tools</b> (polygon, rectangle, square, ellipse, circle, freehand): Shift adds to the selected shape, Alt subtracts "
        "(or use the subtract version), Ctrl+Shift clips to the selection. Freehand from a selected shape's border back to it redraws that stretch; Closed Freehand always closes the stroke (its subtract version too).</p>"
        "<p><b>Brush</b> (B) paints into the selected shape, the eraser cuts, Nudge Border pushes the border; Alt+wheel sizes the brush.</p>"
        "<p><b>Magic wand</b> (W) picks the area around a click whose color is like it, at the level on screen.</p>"
        "<p><b>Smart outline</b> (in the wand's flyout) outlines the object under a click with MobileSAM: it reads the view once it stops moving, "
        "shows the outline under the pointer, and a click applies it; click again on the same spot for the next outline it found. "
        "Prompt: Circle asks for the object containing points spread over a circle around the pointer (Alt+wheel sizes it).</p>"
        "<h3>Extract Region and Convert Slide</h3>"
        "<p>The crop tool (X) writes part of the slide as a new slide file, as ImageScope does: drag a rectangle, then choose the size "
        "(100% to 6.25%), the format (or a flat JPEG, PNG or TIFF image) and its compression, the ICC profile (embed, apply or ignore), "
        "a description, and which of the label, macro and thumbnail go along. Copying the slide's own tiles (lossless) grows the region "
        "to its tile grid, outlined on the slide. Shapes in the region can go with it. The estimated file size shows as you choose. "
        "While it runs you see how far it is, the time so far and the time left; Details shows the wsitools command and each step. "
        "With Open when done checked the new slide opens once written; otherwise Open opens it. The dialog stays open until you close it. "
        "File &gt; Convert Slide does the same for the whole slide. The work is done by wsitools, which comes with OpenScope.</p>"
        "<h3>Snapshot</h3>"
        "<p>The camera, or File &gt; Snapshot (Ctrl+Shift+S), saves a picture of the view, or of the whole slide at a size you pick, as "
        "PNG, JPEG or BMP (or copies it), with or without the annotations and a scale bar. Past the slide's edges it's white, dark gray, black or (PNG) transparent.</p>"
        "<h3>Selecting and editing</h3>"
        "<p>Click to select, Ctrl+click to add or remove, Shift+drag for a box, Ctrl+A for all; Delete removes. Esc cancels. "
        "Drag a selected shape to move it (arrow keys nudge); drag its vertex handles, Shift+drag or double-click an edge to add a vertex, "
        "Alt+click one to remove it. Ctrl+T scales and rotates. Cut, copy, paste and duplicate work as usual.</p>"
        "<p>Box select (M) and lasso select (O) pick the shapes inside (Shift adds, Alt takes away); their vertex versions pick vertices, "
        "which move, nudge and delete together.</p>"
        "<h3>Saving</h3>"
        "<p>Annotations are saved automatically for each slide; export them to share.</p>"));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(text);
    layout->addWidget(buttons);
    resize(640, 560);
}
