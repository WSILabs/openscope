// Visibility shown as an eye (Font Awesome eye / eye-slash), the usual
// convention in layer lists, instead of a checkbox.
//
// In an item view, EyeCheckDelegate draws a checkable column's check state
// as an eye in front of the item's icon and toggles it on a click there; the
// state stays the item's Qt::CheckStateRole, so code reading checkState()
// is unchanged. eyeButton() is the same toggle as a standalone button.
#pragma once

#include <QIcon>
#include <QStyledItemDelegate>

class QAbstractItemView;
class QToolButton;

QIcon eyeIcon(bool visible);

class EyeCheckDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    using QStyledItemDelegate::QStyledItemDelegate;
protected:
    void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override;
    bool editorEvent(QEvent* e, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                     const QModelIndex& index) override;

private:
    // Where the eye is drawn within the cell.
    QRect eyeRect(const QStyleOptionViewItem& opt) const;
};

// Shows `column` of `view` with eyes in place of checkboxes.
void useEyeForChecks(QAbstractItemView* view, int column);
// True right after a click on one of the view's eyes: a double-click
// handler (rename) should leave that double-click alone.
bool eyeJustClicked(const QAbstractItemView* view);

// A flat button showing the eye (setEye sets which); connect its clicked().
QToolButton* eyeButton(QWidget* parent = nullptr);
void setEye(QToolButton* button, bool visible);
