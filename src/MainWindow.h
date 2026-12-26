// MainWindow: menus, status bar, navigator dock and slide-info dialog around
// the SlideView canvas.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QLabel>
#include <QMainWindow>
#include <QPointer>

#include <atomic>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

#include "AnnotationIO.h"
#include "Operations.h"
#include "RecentTools.h"

class Slide;
class SlideView;
class AnnotationModel;
class AnnotationTool;
class PropertiesPanel;
class ToolOptionsBar;
class QTimer;
class QToolBar;
class QAction;
class QDockWidget;
class QListWidget;
class LayersPanel;
class ClassesPanel;
class QMenu;
class SlideGallery;
class GalleryDock;
class QuickReferenceDialog;
class ExtractDialog;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();
    ~MainWindow() override;
    // The window size and dock/toolbar layout saved at the last exit; false
    // if there's none (first run).
    bool restoreLayout();

    SlideView* view() const { return m_view; }
    AnnotationModel* annotations() const { return m_ann; }
    // Opens a slide; returns false and shows/returns the error on failure.
    // The slide joins the open slides (the gallery). A folder of slides
    // just adds its slides there (see openFolder).
    bool openSlide(const QString& path, QString* error = nullptr);
    // Adds the folder's slides to the open slides without showing one.
    void openFolder(const QString& dir);
    // Preferences > Slides > Reopen: the slides open at the last exit (and
    // the one that was shown). Saved on close.
    void restoreSession();
    void saveSession();
    void setColorManagement(bool on);
    // --icc: color management on for this run, without changing the saved
    // setting.
    void setColorManagementForRun(bool on) {
        m_iccOverride = true;
        setColorManagement(on);
    }
    // Benchmark layout: just the canvas, at a fixed logical size. Turns
    // autosave off.
    void setBenchLayout(QSize canvas);
    // Annotation autosave (on by default); off for synthetic benchmark data.
    void setAutosave(bool on);

protected:
    void closeEvent(QCloseEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    void changeEvent(QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    QPointer<QuickReferenceDialog> m_quickRef;  // Help > Quick Reference, while open
    // Normal window; full screen with all the chrome (F11); full screen with
    // just the canvas (Shift+F11). Esc returns to Normal from either.
    enum class Screen { Normal, Full, ViewerOnly };
    void setScreen(Screen s);
    void saveLayout();  // window size and dock/toolbar layout, in the settings
    void showPreferences();
    void applySettings();  // QSettings -> view
    // Objective presets ([ and ] step through them).
    void setObjective(double mag);
    void stepObjective(int dir);

    void openDialog();
    void openFolderDialog();
    void stepSlide(int step);
    // File > Extract Region (and the toolbar's tool): the dialog for
    // `region` (level 0 px); empty: the selected shapes' bounds, else the
    // view.
    void extractRegion(QRect region);
    void showSnapshot();
    QPointer<ExtractDialog> m_extract;
    void findTissue();  // Annotations > Find Tissue  // next (+1) / previous (-1) slide in the gallery
    void closeSlide();      // the shown slide: off the screen and out of the gallery
    void closeAllSlides();
    void closeShownSlide(bool showNext);
    void openPaths(const QStringList& paths);
    void addRecentSlide(const QString& path);  // File > Recent Slides
    void fillRecentMenu();
    void showInfo();                        // the shown slide
    void showInfoFor(const QString& path);  // any slide (a Gallery card)
    void showInfo(const Slide& s);
    void updateStatus();
    void startThumbnail();
    void stopThumbnail();
    // Saves the shown slide's channel display if an edit is waiting.
    void flushChannels();
    void buildAnnotationUi();
    void importAnnotations();
    void exportAnnotations(annio::Format format);
    // Loads the annotation files vendors keep beside the slide (an
    // ImageScope .xml, an NDP.view .ndpa, ...), for a slide with nothing saved.
    void loadSidecars(const QString& slidePath);
    void refreshLayers();
    // An Operations menu acting on the shapes `operands` returns when used.
    QMenu* operationsMenu(QWidget* parent, const QString& title, std::function<std::vector<FeatureId>()> operands);
    void runOperation(ops::Op op, const std::vector<FeatureId>& ids);
    bool askParams(ops::Op op, ops::Params* p);  // the operation's dialog; false = canceled
    void flushAutosave();  // save now if a save is pending
    void saveNow();

    SlideView* m_view;
    QWidget* m_canvas;  // window container hosting m_view
    QAction* m_navAct;
    SlideGallery* m_gallery = nullptr;
    GalleryDock* m_galleryDock = nullptr;
    QAction* m_nextSlideAct = nullptr;
    QAction* m_prevSlideAct = nullptr;
    QAction* m_closeAct;
    QAction* m_colorAct;
    QAction* m_infoAct;
    AnnotationModel* m_ann;
    AnnotationTool* m_tool;
    QDockWidget* m_layerDock;
    bool m_benchLayout = false;
    int m_defaultRotation = 0;  // the shown slide's (Slide::defaultRotation)
    void rotateView(int byDegrees);  // View > Rotate Right / Left
    bool m_iccOverride = false;  // --icc: on for this run only, not saved
    QMenu* m_recentMenu = nullptr;
    QByteArray m_normalGeometry, m_normalState;  // from before full screen
    LayersPanel* m_layersPanel;
    QDockWidget* m_classesDock;
    ClassesPanel* m_classesPanel;
    QMenu* m_classMenu;  // Set Class (Ctrl+0-9)
    PropertiesPanel* m_props;
    QDockWidget* m_propsDock;
    class ChannelsPanel* m_channelsPanel = nullptr;
    QDockWidget* m_channelsDock = nullptr;
    QTimer* m_channelsTimer = nullptr;  // saves and redraws the navigator after edits
    class ChannelProbe* m_probe = nullptr;  // channel values under the pointer
    QLabel* m_channelLabel = nullptr;       // ... the visible ones, in the status bar
    QTimer* m_autosaveTimer;
    QToolBar* m_mainBar = nullptr;
    QAction* m_slideToolsEnd = nullptr;  // main toolbar: Extract Region (and later Snapshot) go before it
    QString m_slideKey;  // autosave identity of the open slide
    // Where each slide opened this session was left (by slide key), so
    // going back to it in the gallery returns there instead of fitting.
    struct SavedView { double cx = 0, cy = 0, scale = 1; bool fit = true; };
    QHash<QString, SavedView> m_savedViews;
    void rememberView();
    bool m_autosave = true;
    bool m_restoring = false;
    QAction* m_sidecarAct = nullptr;  // Annotations > Load Files Beside Slides

    QAction* m_delAct = nullptr;
    QAction* m_selectAct = nullptr;  // the Select / Pan tool
    // Tools picked lately, for the slide's right-click menu; and each tool's
    // keys, as its menu item shows them.
    RecentTools<QAction*> m_recentTools{nullptr};
    QHash<QAction*, QString> m_toolKeys;
    ToolOptionsBar* m_toolOptions = nullptr;
    QAction* m_toolOptionsAct = nullptr;  // View > Tool Options
    // Shows the options bar when it's wanted and the active tool has settings.
    void updateToolOptions();

    QList<QAction*> m_annActs;  // enabled only with a slide open
    QAction* m_fullAct;
    QAction* m_viewerOnlyAct;
    Screen m_screen = Screen::Normal;
    bool m_wasMaximized = false;
    QList<QWidget*> m_hiddenChrome;  // what ViewerOnly hid, to show again
    QList<QAction*> m_magActs;       // need a slide with a known magnification
    QLabel* m_magLabel;
    QLabel *m_fileLabel, *m_zoomLabel, *m_levelLabel, *m_posLabel, *m_loadLabel, *m_iccLabel;
    QPointF m_cursor;
    std::thread m_thumbThread;
    std::shared_ptr<std::atomic<bool>> m_thumbCancel;
};
