// MainWindow: menus, status bar, navigator dock and slide-info dialog around
// the SlideView canvas.
#pragma once

#include <QLabel>
#include <QMainWindow>

#include <atomic>
#include <memory>
#include <thread>

class SlideView;
class Navigator;
class AnnotationModel;
class AnnotationTool;
class QAction;
class QDockWidget;
class QListWidget;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();
    ~MainWindow() override;

    SlideView* view() const { return m_view; }
    AnnotationModel* annotations() const { return m_ann; }
    // Opens a slide; returns false and shows/returns the error on failure.
    bool openSlide(const QString& path, QString* error = nullptr);
    void setColorManagement(bool on);
    // Benchmark layout: just the canvas, at a fixed logical size.
    void setBenchLayout(QSize canvas);

protected:
    void closeEvent(QCloseEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    void openDialog();
    void closeSlide();
    void showInfo();
    void updateStatus();
    void startThumbnail();
    void stopThumbnail();
    void buildAnnotationUi();
    void importAnnotations();
    void exportAnnotations(bool wsiViewer);
    bool maybeSaveAnnotations();  // false = user cancelled
    void refreshLayers();

    SlideView* m_view;
    QWidget* m_canvas;  // window container hosting m_view
    Navigator* m_nav;
    QDockWidget* m_navDock;
    QAction* m_closeAct;
    QAction* m_colorAct;
    QAction* m_infoAct;
    AnnotationModel* m_ann;
    AnnotationTool* m_tool;
    QDockWidget* m_layerDock;
    QListWidget* m_layerList;
    QList<QAction*> m_annActs;  // enabled only with a slide open
    QLabel *m_fileLabel, *m_zoomLabel, *m_levelLabel, *m_posLabel, *m_loadLabel, *m_iccLabel;
    QPointF m_cursor;
    std::thread m_thumbThread;
    std::shared_ptr<std::atomic<bool>> m_thumbCancel;
};
