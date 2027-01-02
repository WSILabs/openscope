// SlideGallery: the open slides, however they were opened (File > Open, Open
// Folder, drag and drop, the command line), each shown as a card like a
// glass slide: its label image on the left, its thumbnail on the right, its
// name below, and how many annotations it has saved. Clicking a card shows
// that slide; its ✕ (on hover) or its context menu closes it. One slide is
// shown at a time; the others are just listed (no file stays open for them).
//
// Cards fill in as a few worker threads open each slide (headers only) and
// read its label and thumbnail.
//
// GalleryDock holds it in a dock that collapses to a thin strip at the
// window's edge.
#pragma once

#include <QDockWidget>
#include <QHash>
#include <QStringList>
#include <QWidget>

#include <atomic>
#include <memory>

class QLabel;
class QLineEdit;
class QListView;
class QMainWindow;
class QSortFilterProxyModel;
class Slide;
class QStackedWidget;
class QStandardItemModel;
class QStandardItem;
class QThreadPool;
class QVariantAnimation;

namespace slidefolder {

// The DICOM slides among the files directly in `dir`, one per series
// (libwsireader's listing: files are found by their DICM preamble, whatever
// their names): {dir} when they're all one series (the folder is that
// slide), a file of each series when there are several (libwsireader opens
// a file's whole series), none when there are no whole-slide instances.
QStringList dicomSlides(const QString& dir);
// A folder that is itself one slide: a single DICOM-WSI series.
bool isSlideFolder(const QString& dir);
// The slides in `dir`, sorted by name (numbers in names compare as numbers):
// slide files, its own DICOM series, and subfolders' DICOM series (see
// dicomSlides). With `recursive`, also slides further down (a DZI's _files
// folder isn't searched). Paths are absolute.
QStringList slidesIn(const QString& dir, bool recursive);

}  // namespace slidefolder

class SlideGallery : public QWidget {
    Q_OBJECT
public:
    explicit SlideGallery(QWidget* parent = nullptr);
    ~SlideGallery() override;

    // Adds slides to the end of the list (ones already listed are skipped);
    // returns how many were new. `open`, a slide already open (the one on
    // screen), gives its card without opening the file again.
    int addSlides(const QStringList& paths, std::shared_ptr<const Slide> open = {});
    void removeSlide(const QString& path);
    void clear();
    QStringList slides() const;  // in list order
    int count() const;
    // Reads the slide's card again (its thumbnail after View > Rotate).
    void reload(const QString& slidePath);
    void reloadAll();  // every card (after a preference that changes them)
    // The panel's width: one column of cards and the vertical scroll bar.
    int panelWidth() const;
    bool contains(const QString& path) const;
    // The card's name: the file or folder name, or for one series of a
    // folder of DICOM files, the slide's identifier or series description.
    QString displayName(const QString& path) const;
    // The card is a plain picture's (no label; its thumbnail fills the card),
    // once read.
    bool isPicture(const QString& path) const;
    // The card's thumbnail, once read (tests).
    QImage thumbnail(const QString& path) const;
    // Marks the shown slide's card (empty: none).
    void setCurrent(const QString& slidePath);
    // The slide `step` cards from the shown one, in the listed (filtered)
    // order; empty at either end. With no slide shown, the first card
    // (step > 0) or the last one.
    QString neighbor(int step) const;
    // Replaces the card's thumbnail (the open fluorescence slide's, as its
    // channels are shown now); `image` is turned as the slide is shown.
    void setThumbnail(const QString& slidePath, const QImage& image);
    // Updates the slide's count of saved annotations (after an autosave).
    void setAnnotationCount(const QString& slidePath, int count);
    // Thumbnails (and labels with their own profile) in sRGB, as the View
    // menu's color management sets; redraws the cards when it changes.
    void setColorManagement(bool on);

    // Finding where a slide's tiles are (Slide::indexLevels): only DICOM
    // slides without an offset table need it. A card learns it when it's
    // read (indexNeeded); whoever indexes the slide then sets Done or
    // Failed, and a failed card shows a warning.
    enum IndexState { IndexNotNeeded, IndexNeeded, IndexDone, IndexFailed };
    IndexState indexState(const QString& slidePath) const;
    void setIndexState(const QString& slidePath, IndexState state);
    // The slides still IndexNeeded, nearest the shown card first.
    QStringList slidesToIndex() const;

signals:
    // A card has been read and its slide needs indexing.
    void indexNeeded(const QString& slidePath);
    void openRequested(const QString& slidePath);
    void closeRequested(const QString& slidePath);
    void closeAllRequested();
    void closeOthersRequested(const QString& keepPath);
    void infoRequested(const QString& slidePath);

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void load(const QString& path, std::shared_ptr<const Slide> open = {});
    void updateTitle();
    void updateToolTip(QStandardItem* item);  // path, saved annotations, ICC profile
    void refreshHover();  // the card now under the mouse, without waiting for a move

    QString m_current;
    QPoint m_pressPos;  // in the list's viewport: a click on a card's ✕ closes it
    QLabel* m_title;
    QLineEdit* m_filter;
    QListView* m_list;
    QStandardItemModel* m_model;
    QSortFilterProxyModel* m_proxy;
    QHash<QString, QStandardItem*> m_items;  // by lowercased path
    QThreadPool* m_pool;
    std::shared_ptr<std::atomic<bool>> m_cancel;  // replaced by clear() and setColorManagement()
    bool m_colorManaged = false;
};

class GalleryDock : public QDockWidget {
    Q_OBJECT
public:
    explicit GalleryDock(QMainWindow* window);
    SlideGallery* gallery() const { return m_gallery; }
    bool collapsed() const { return m_collapsed; }
    // Slides the panel to a strip at the window's edge, or back out.
    void setCollapsed(bool collapsed, bool animate = true);
    // View > Collapse Gallery (checkable).
    QAction* collapseAction() const { return m_collapseAct; }

private:
    void animateWidth(int from, int to, std::function<void()> done);

    QMainWindow* m_window;
    SlideGallery* m_gallery;
    QStackedWidget* m_stack;
    QWidget* m_strip;
    QWidget* m_titleBar;
    QWidget* m_noTitleBar;
    QAction* m_collapseAct;
    QVariantAnimation* m_anim = nullptr;
    bool m_collapsed = false;
};
