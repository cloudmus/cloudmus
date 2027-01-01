#include "CurrentTrackButton.h"

#include <QEasingCurve>
#include <QEvent>
#include <QListView>
#include <QPainter>
#include <QScrollBar>
#include <QTimer>
#include <QVariantAnimation>

#include "Icons.h"
#include "Shadow.h"
#include "SmoothScroller.h"
#include "Tokens.h"
#include "TrackListModel.h"

namespace Ui {

using ViewModel::TrackListModel;

namespace {
constexpr int kDiameter = 40;
constexpr int kEdge = 16; // from the list's edges, the same in every front
constexpr int kShadowReach = 10;
constexpr int kShadowOffsetY = 3;
constexpr int kShadowMaxAlpha = 40;
constexpr int kIconSize = 24;
constexpr int kAppearMs = 160;
constexpr qreal kAppearScale = 0.8;
} // namespace

CurrentTrackButton::CurrentTrackButton(QListView* list, SmoothScroller* scroller)
    // A child of the list, not of its viewport, whose scrolling would carry
    // it along (see OverlayScrollBar).
    : QAbstractButton(list)
    , list_(list)
    , scroller_(scroller)
{
    setObjectName(QStringLiteral("currentTrackButton"));
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    setToolTip(tr("To the current track"));
    setAccessibleName(tr("To the current track"));
    hide();

    appear_ = new QVariantAnimation(this);
    appear_->setDuration(kAppearMs);
    appear_->setEasingCurve(QEasingCurve::OutCubic);
    connect(appear_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        progress_ = value.toReal();
        setVisible(progress_ > 0);
        update();
    });
    connect(this, &QAbstractButton::clicked, this, &CurrentTrackButton::goToRow);

    QScrollBar* bar = list_->verticalScrollBar();
    connect(bar, &QScrollBar::valueChanged, this, &CurrentTrackButton::refresh);
    // The list has laid its rows out.
    connect(bar, &QScrollBar::rangeChanged, this, &CurrentTrackButton::refresh);
    list_->viewport()->installEventFilter(this);

    QAbstractItemModel* model = list_->model();
    connect(model, &QAbstractItemModel::rowsInserted, this, &CurrentTrackButton::findRowLater);
    connect(model, &QAbstractItemModel::rowsRemoved, this, &CurrentTrackButton::findRowLater);
    connect(model, &QAbstractItemModel::rowsMoved, this, &CurrentTrackButton::findRowLater);
    connect(model, &QAbstractItemModel::layoutChanged, this, &CurrentTrackButton::findRowLater);
    connect(model, &QAbstractItemModel::modelReset, this, &CurrentTrackButton::findRowLater);
    connect(model, &QAbstractItemModel::dataChanged, this,
        [this](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
            if (roles.isEmpty() || roles.contains(TrackListModel::IsCurrentRole))
                findRowLater();
        });
    reposition();
    findRowLater();
}

void CurrentTrackButton::setSuppressed(bool suppressed)
{
    suppressed_ = suppressed;
    refresh();
}

void CurrentTrackButton::findRowLater()
{
    if (std::exchange(findPending_, true))
        return;
    QTimer::singleShot(0, this, &CurrentTrackButton::findRow);
}

void CurrentTrackButton::findRow()
{
    findPending_ = false;
    row_ = QModelIndex();
    const QAbstractItemModel* model = list_->model();
    for (int row = 0; row < model->rowCount(); ++row) {
        const QModelIndex index = model->index(row, 0);
        if (index.data(TrackListModel::IsCurrentRole).toBool()) {
            row_ = index;
            break;
        }
    }
    refresh();
}

void CurrentTrackButton::refresh()
{
    bool offered = false;
    if (row_.isValid() && !suppressed_) {
        const QRect rect = list_->visualRect(row_);
        const int seen = rect.intersected(list_->viewport()->rect()).height();
        offered = rect.height() > 0 && seen * 2 < rect.height();
        // Kept as it was while going, not to flip on the way out.
        if (offered && above_ != (rect.center().y() < list_->viewport()->height() / 2)) {
            above_ = !above_;
            update();
        }
    }
    if (offered == offered_)
        return;
    offered_ = offered;
    appear_->stop();
    appear_->setStartValue(progress_);
    appear_->setEndValue(offered ? 1.0 : 0.0);
    appear_->start();
    if (offered) {
        show();
        raise();
    }
}

void CurrentTrackButton::reposition()
{
    const QRect viewport = list_->viewport()->geometry();
    const int side = kDiameter + 2 * kShadowReach;
    setGeometry(viewport.right() + 1 - kEdge - kDiameter - kShadowReach,
        viewport.bottom() + 1 - kEdge - kDiameter - kShadowReach, side, side);
}

void CurrentTrackButton::goToRow()
{
    if (!row_.isValid())
        return;
    const QRect rect = list_->visualRect(row_);
    const int scroll = list_->verticalScrollBar()->value();
    scroller_->centerIfHidden(rect.top() + scroll, rect.top() + rect.height() + scroll, 0);
}

bool CurrentTrackButton::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == list_->viewport() && (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
        reposition();
        refresh();
    }
    return QAbstractButton::eventFilter(watched, event);
}

QRectF CurrentTrackButton::circle() const { return QRectF(kShadowReach, kShadowReach, kDiameter, kDiameter); }

bool CurrentTrackButton::hitButton(const QPoint& pos) const
{
    const QPointF from = QPointF(pos) - circle().center();
    return QPointF::dotProduct(from, from) <= kDiameter * kDiameter / 4.0;
}

void CurrentTrackButton::paintEvent(QPaintEvent*)
{
    const Theme::Palette& pal = Theme::palette();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setOpacity(progress_);
    const qreal scale = kAppearScale + (1.0 - kAppearScale) * progress_;
    const QPointF center = circle().center();
    painter.translate(center);
    painter.scale(scale, scale);
    painter.translate(-center);

    Theme::paintSoftShadow(&painter, circle().toRect(), kShadowReach, kShadowOffsetY, kShadowMaxAlpha, kDiameter / 2);
    painter.setPen(Qt::NoPen);
    painter.setBrush(isDown() ? pal.surface300 : pal.surfaceRaised);
    painter.drawEllipse(circle());
    const QRect icon(int(center.x()) - kIconSize / 2, int(center.y()) - kIconSize / 2, kIconSize, kIconSize);
    Theme::icon(
        above_ ? QStringLiteral("arrow_upward") : QStringLiteral("arrow_downward"), Theme::IconColor::Ink, kIconSize)
        .paint(&painter, icon);
}

} // namespace Ui
