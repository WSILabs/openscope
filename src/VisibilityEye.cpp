#include "VisibilityEye.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QDateTime>
#include <QStyleHints>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>

#include "Icons.h"

namespace {
constexpr int kGap = 4;  // between the eye and the item's own icon

int eyeWidth(const QStyleOptionViewItem& opt) { return opt.decorationSize.height(); }
}  // namespace

QIcon eyeIcon(bool visible) { return faIcon(visible ? QStringLiteral("eye") : QStringLiteral("eye-slash")); }

void EyeCheckDelegate::initStyleOption(QStyleOptionViewItem* opt, const QModelIndex& index) const {
    QStyledItemDelegate::initStyleOption(opt, index);
    if (!(opt->features & QStyleOptionViewItem::HasCheckIndicator)) return;
    // No checkbox: the eye goes in front of the icon instead, as one wider
    // decoration, so the style lays the row out (and highlights it) as one.
    const bool on = opt->checkState != Qt::Unchecked;
    opt->features &= ~QStyleOptionViewItem::HasCheckIndicator;
    const QSize icon = opt->decorationSize;
    const int ew = eyeWidth(*opt);
    const bool hasIcon = opt->features & QStyleOptionViewItem::HasDecoration;
    const QSize total(ew + (hasIcon ? kGap + icon.width() : 0), icon.height());
    const qreal dpr = opt->widget ? opt->widget->devicePixelRatioF() : qApp->devicePixelRatio();
    QPixmap pm(total * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    {
        QPainter p(&pm);
        // Dimmed when hidden, so hidden rows stand out at a glance.
        eyeIcon(on).paint(&p, QRect(0, 0, ew, icon.height()), Qt::AlignCenter, on ? QIcon::Normal : QIcon::Disabled);
        if (hasIcon) opt->icon.paint(&p, QRect(ew + kGap, 0, icon.width(), icon.height()));
    }
    opt->icon = QIcon(pm);
    opt->decorationSize = total;
    opt->features |= QStyleOptionViewItem::HasDecoration;
}

QRect EyeCheckDelegate::eyeRect(const QStyleOptionViewItem& option) const {
    const QWidget* w = option.widget;
    QStyle* st = w ? w->style() : QApplication::style();
    const QRect deco = st->subElementRect(QStyle::SE_ItemViewItemDecoration, &option, w);
    return QRect(deco.left(), deco.top(), eyeWidth(option), deco.height());
}

bool EyeCheckDelegate::editorEvent(QEvent* e, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                                   const QModelIndex& index) {
    const Qt::ItemFlags flags = model->flags(index);
    const QVariant state = index.data(Qt::CheckStateRole);
    if (!(flags & Qt::ItemIsUserCheckable) || !(flags & Qt::ItemIsEnabled) || !state.isValid())
        return QStyledItemDelegate::editorEvent(e, model, option, index);
    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);
    switch (e->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick: {
        auto* me = static_cast<QMouseEvent*>(e);
        if (me->button() != Qt::LeftButton || !eyeRect(opt).contains(me->position().toPoint())) return false;
        if (parent()) parent()->setProperty("eyeClickMs", QDateTime::currentMSecsSinceEpoch());
        // Toggle on release; swallow the press and double-click so they
        // neither select the row nor start a rename.
        if (e->type() != QEvent::MouseButtonRelease) return true;
        break;
    }
    case QEvent::KeyPress: {
        const int key = static_cast<QKeyEvent*>(e)->key();
        if (key != Qt::Key_Space && key != Qt::Key_Select) return false;
        break;
    }
    default:
        return false;
    }
    const auto cur = static_cast<Qt::CheckState>(state.toInt());
    return model->setData(index, cur == Qt::Unchecked ? Qt::Checked : Qt::Unchecked, Qt::CheckStateRole);
}

void useEyeForChecks(QAbstractItemView* view, int column) {
    view->setItemDelegateForColumn(column, new EyeCheckDelegate(view));
}

bool eyeJustClicked(const QAbstractItemView* view) {
    const QVariant at = view->property("eyeClickMs");
    return at.isValid() && QDateTime::currentMSecsSinceEpoch() - at.toLongLong() <= QGuiApplication::styleHints()->mouseDoubleClickInterval() + 100;
}

QToolButton* eyeButton(QWidget* parent) {
    // Not checkable: a checked button gets the accent fill, which would
    // shout on every visible row.
    auto* b = new QToolButton(parent);
    b->setAutoRaise(true);
    b->setObjectName(QStringLiteral("visible"));
    b->setToolTip(QObject::tr("Show or hide"));
    setEye(b, true);
    return b;
}

void setEye(QToolButton* b, bool visible) {
    b->setIcon(eyeIcon(visible));
    b->setProperty("shown", visible);
}
