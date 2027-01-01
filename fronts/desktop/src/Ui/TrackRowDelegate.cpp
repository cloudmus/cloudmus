#include "TrackRowDelegate.h"

#include <QAbstractItemView>
#include <QEasingCurve>
#include <QFont>
#include <QIcon>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>

#include <cmath>

#include "AccentStrip.h"
#include "ActiveTracks.h"
#include "CoverArtCache.h"
#include "CoverPlaceholder.h"
#include "FocusRing.h"
#include "FrameClock.h"
#include "Icons.h"
#include "Metrics.h"
#include "Radius.h"
#include "Spacing.h"
#include "Tokens.h"
#include "TrackListModel.h"
#include "Typography.h"

namespace Ui {

using ViewModel::trackCountText;
using ViewModel::TrackListModel;

namespace {
void fillRoundedRect(QPainter* painter, const QRect& rect, const QColor& color, int radius)
{
    if (radius <= 0) {
        // Plain axis-aligned fill — no antialiased path edges, which leave
        // faint seams between adjacent full-width rows.
        painter->fillRect(rect, color);
        return;
    }
    QPainterPath path;
    path.addRoundedRect(rect, radius, radius);
    painter->fillPath(path, color);
}

constexpr int kColumnGap = Theme::Spacing::space2;
constexpr int kCachedDotSize = 6;
// What's downloaded is marked with a faint accent, as on mobile (TrackRow.qml).
constexpr qreal kDownloadedAlpha = 0.35;
constexpr qreal kUnavailableAlpha = 0.45;
// Cover and texts of what has played, the same in every front.
constexpr qreal kPlayedOpacity = 0.5;

// The grip: two lines, at the row's right end. Its right edge stays clear of
// the overlay scrollbar's strip, which would take the press.
constexpr int kGripWidth = 16;
constexpr int kGripHeight = 10;
constexpr int kGripLine = 2;
constexpr int kGripEdge = 12;
// What the right column gives way for it, shown or not: nothing shifts as
// the pointer goes over the rows.
constexpr int kGripReserve = kGripEdge + kGripWidth;
// How far around it still counts as the grip.
constexpr int kGripSlack = 6;

// The cover's dark scrim under the play button and the bars: fixed, not a
// theme token — what's under it is a cover, not a theme surface.
constexpr int kScrimAlpha = 140;
constexpr int kPlayingScrimAlpha = 128; // the mobile front's #80000000

constexpr int kPressedScrimAlpha = 185;
constexpr int kPlayIconSize = 18;
constexpr int kPressedIconSize = 14;

// Three bars moving out of step over the playing row's cover, the same as
// the mobile front's EqualizerBars.qml: not tied to the music. Each swings
// between a low and a high share of the height and back, one way per
// `period`, eased in and out.
struct EqualizerBar {
    int periodMs;
    qreal low;
    qreal high;
};
constexpr EqualizerBar kEqualizerBars[3] = { { 430, 0.35, 0.85 }, { 310, 0.55, 1.0 }, { 520, 0.25, 0.7 } };
constexpr int kEqualizerBarWidth = 3;
constexpr int kEqualizerBarGap = 2;
constexpr int kEqualizerHeight = 14;

// `rise` 0 -> 1 grows the bars up from nothing, one after another, when a
// track starts.
void paintEqualizer(QPainter* painter, const QRect& cover, qint64 timeMs, qreal rise)
{
    const int totalWidth = 3 * kEqualizerBarWidth + 2 * kEqualizerBarGap;
    const qreal left = cover.center().x() + 0.5 - totalWidth / 2.0;
    const qreal baseline = cover.center().y() + 0.5 + kEqualizerHeight / 2.0;
    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor(255, 255, 255));
    for (int i = 0; i < 3; ++i) {
        const EqualizerBar& bar = kEqualizerBars[i];
        const qreal phase = std::fmod(qreal(timeMs), 2.0 * bar.periodMs) / bar.periodMs;
        const qreal swing = phase < 1.0 ? phase : 2.0 - phase;
        const qreal eased = (1.0 - std::cos(M_PI * swing)) / 2.0;
        qreal share = bar.low + (bar.high - bar.low) * eased;
        if (rise < 1.0) {
            const qreal own = qBound(0.0, (rise - i * 0.15) / 0.7, 1.0);
            share *= QEasingCurve(QEasingCurve::OutBack).valueForProgress(own);
        }
        const qreal height = qMax(0.0, kEqualizerHeight * share);
        if (height <= 0)
            continue;
        const qreal radius = qMin(kEqualizerBarWidth / 2.0, height / 2.0);
        painter->drawRoundedRect(
            QRectF(left + i * (kEqualizerBarWidth + kEqualizerBarGap), baseline - height, kEqualizerBarWidth, height),
            radius, radius);
    }
}
} // namespace

namespace {
constexpr int kCoverFadeMs = 250;
// The play button comes in quick, so the list feels responsive, and
// leaves a bit slower, so moving across rows leaves a short trail rather
// than flicker.
constexpr int kHoverInMs = 120;
constexpr int kHoverOutMs = 220;
// The greeting of a newly started track: the row's accent flash and the
// bars' rise.
constexpr int kPlayStartMs = 700;
constexpr qreal kPlayFlashAlpha = 0.28;
// The pulse from a pressed play button.
constexpr int kPulseMs = 380;
// A frame past an animation's end, so its final state gets painted.
constexpr int kFinalFrameMs = 32;
// What to repaint for a view: item views hand the delegate the view itself
// as option.widget, but rows are painted on (and in the coordinates of)
// its viewport.
QWidget* paintTarget(const QWidget* view)
{
    auto* widget = const_cast<QWidget*>(view);
    if (auto* area = qobject_cast<QAbstractScrollArea*>(widget))
        return area->viewport();
    return widget;
}
} // namespace

TrackRowDelegate::TrackRowDelegate(Covers::CoverArtCache* coverCache, QObject* parent)
    : QStyledItemDelegate(parent)
    , coverCache_(coverCache)
{
    clock_.start();
    ticker_ = new FrameTicker(this);
    connect(ticker_, &FrameTicker::frame, this, &TrackRowDelegate::tick);
    equalizerTicker_ = new AmbientTicker(this);
    connect(equalizerTicker_, &AmbientTicker::frame, this, &TrackRowDelegate::repaintEqualizers);
}

void TrackRowDelegate::tick()
{
    const qint64 now = clock_.elapsed();
    bool animating = false;
    for (auto it = fadeStartMs_.begin(); it != fadeStartMs_.end();) {
        if (now - it.value() > kCoverFadeMs + kFinalFrameMs) {
            it = fadeStartMs_.erase(it);
        } else {
            animating = true;
            ++it;
        }
    }
    if (playStartMs_ >= 0 && now - playStartMs_ <= kPlayStartMs + kFinalFrameMs)
        animating = true;
    if (pulseStartMs_ >= 0 && now - pulseStartMs_ <= kPulseMs + kFinalFrameMs)
        animating = true;
    for (auto it = hoverFades_.begin(); it != hoverFades_.end();) {
        const qreal value = hoverValue(it.value(), now);
        // A row hovered and fully faded in keeps its entry (that's how
        // paint() tells when the hover leaves) but needs no frames.
        const bool settledIn = it->in && value >= 1.0 && now - it->startMs > kHoverInMs + kFinalFrameMs;
        if (!it.key().isValid() || (!it->in && value <= 0.0)) {
            it = hoverFades_.erase(it);
            continue;
        }
        if (!settledIn)
            animating = true;
        ++it;
    }

    for (const QPointer<QWidget>& view : std::as_const(animatedViews_)) {
        if (view)
            paintTarget(view)->update();
    }
    if (!animating) {
        ticker_->stop();
        animatedViews_.clear();
    }
}

void TrackRowDelegate::animateView(const QWidget* view) const
{
    if (view != nullptr)
        animatedViews_.insert(const_cast<QWidget*>(view), const_cast<QWidget*>(view));
    if (ticker_->state() != QAbstractAnimation::Running)
        ticker_->start();
}

void TrackRowDelegate::repaintEqualizers()
{
    if (equalizerRects_.isEmpty()) {
        equalizerTicker_->stop();
        return;
    }
    for (const EqualizerRect& entry : std::as_const(equalizerRects_)) {
        if (entry.view)
            paintTarget(entry.view)->update(entry.rect);
    }
    equalizerRects_.clear();
}

void TrackRowDelegate::scheduleEqualizer(const QWidget* view, const QRect& rect) const
{
    if (view == nullptr)
        return;
    auto* widget = const_cast<QWidget*>(view);
    EqualizerRect& entry = equalizerRects_[widget];
    entry.view = widget;
    entry.rect = entry.rect.isNull() ? rect : entry.rect.united(rect);
    if (!equalizerTicker_->isRunning())
        equalizerTicker_->start();
}

qreal TrackRowDelegate::hoverValue(const HoverFade& fade, qint64 nowMs)
{
    const qreal elapsed = nowMs - fade.startMs;
    return fade.in ? qMin(1.0, fade.from + elapsed / kHoverInMs) : qMax(0.0, fade.from - elapsed / kHoverOutMs);
}

qreal TrackRowDelegate::playButtonProgress(const QModelIndex& index, bool hovered, const QWidget* view) const
{
    const qint64 now = clock_.elapsed();
    const QPersistentModelIndex key(index);
    auto it = hoverFades_.find(key);
    if (it == hoverFades_.end()) {
        if (!hovered)
            return 0.0;
        it = hoverFades_.insert(key, HoverFade { true, 0.0, now });
    } else if (it->in != hovered) {
        // Turned around mid-fade: carry on from where it is.
        *it = HoverFade { hovered, hoverValue(*it, now), now };
    }
    const qreal value = hoverValue(*it, now);
    if (hovered ? value < 1.0 : value > 0.0)
        animateView(view);
    return QEasingCurve(QEasingCurve::InOutSine).valueForProgress(value);
}

qreal TrackRowDelegate::playStartProgress(const QWidget* view) const
{
    if (playStartMs_ < 0)
        return 1.0;
    const qreal t = qBound(0.0, qreal(clock_.elapsed() - playStartMs_) / kPlayStartMs, 1.0);
    if (t < 1.0)
        animateView(view);
    return t;
}

qreal TrackRowDelegate::pulseProgress(const QModelIndex& index, const QWidget* view) const
{
    if (pulseStartMs_ < 0 || !pulseIndex_.isValid() || pulseIndex_ != index)
        return -1.0;
    const qreal t = qreal(clock_.elapsed() - pulseStartMs_) / kPulseMs;
    if (t >= 1.0)
        return -1.0;
    animateView(view);
    return qMax(0.0, t);
}

void TrackRowDelegate::setPlaying(bool playing) { playing_ = playing; }

void TrackRowDelegate::paintThumb(
    QPainter* painter, const QRect& thumb, const QString& coverUrl, const QString& stableId, const QWidget* view) const
{
    const QPixmap pixmap = coverUrl.isEmpty() ? QPixmap() : coverCache_->pixmap(coverUrl, thumb.size());
    if (pixmap.isNull()) {
        Theme::paintCoverPlaceholder(painter, thumb, stableId);
        if (!coverUrl.isEmpty())
            placeholderShown_.insert(coverUrl);
        return;
    }

    // Arrived since this URL was last painted as a placeholder: start its
    // fade-in. Covers already cached (scrolling back, reopening a list)
    // never showed the placeholder and just appear.
    if (placeholderShown_.remove(coverUrl)) {
        fadeStartMs_.insert(coverUrl, clock_.elapsed());
        animateView(view);
    }
    qreal opacity = 1.0;
    if (auto it = fadeStartMs_.constFind(coverUrl); it != fadeStartMs_.constEnd()) {
        const qreal t = qBound(0.0, qreal(clock_.elapsed() - it.value()) / kCoverFadeMs, 1.0);
        opacity = QEasingCurve(QEasingCurve::OutCubic).valueForProgress(t);
        if (opacity < 1.0) {
            Theme::paintCoverPlaceholder(painter, thumb, stableId);
            animateView(view);
        }
    }

    painter->save();
    QPainterPath clip;
    clip.addRoundedRect(thumb, Theme::Radius::coverArtSm, Theme::Radius::coverArtSm);
    painter->setClipPath(clip);
    painter->setOpacity(painter->opacity() * opacity);
    painter->drawPixmap(thumb, pixmap);
    painter->restore();
}

void TrackRowDelegate::setCurrentlyPlaying(const QString& sourceId, const QString& trackId, bool animate)
{
    const bool changed = sourceId != currentSourceId_ || trackId != currentTrackId_;
    currentSourceId_ = sourceId;
    currentTrackId_ = trackId;
    if (!changed)
        return;
    playStartMs_ = (animate && !trackId.isEmpty()) ? clock_.elapsed() : -1;
}

void TrackRowDelegate::setRowInsets(int left, int right)
{
    insetLeft_ = left;
    insetRight_ = right;
}

QRect TrackRowDelegate::thumbRect(const QRect& rowRect) const
{
    const int margin = (rowRect.height() - kThumbSize) / 2;
    return QRect(rowRect.left() + margin, rowRect.top() + margin, kThumbSize, kThumbSize);
}

QString TrackRowDelegate::formatDuration(qint64 ms)
{
    const qint64 totalSeconds = ms / 1000;
    const qint64 minutes = totalSeconds / 60;
    const qint64 seconds = totalSeconds % 60;
    return QStringLiteral("%1:%2").arg(minutes).arg(seconds, 2, 10, QLatin1Char('0'));
}

QString TrackRowDelegate::formatPlayedAt(const QDateTime& utcWhen)
{
    const QDateTime local = utcWhen.toLocalTime();
    const QDate today = QDate::currentDate();
    const QDate date = local.date();
    QString datePart;
    if (date == today)
        datePart = tr("Today");
    else if (date == today.addDays(-1))
        datePart = tr("Yesterday");
    else
        datePart = local.date().toString(QStringLiteral("dd.MM.yyyy"));
    return QStringLiteral("%1, %2").arg(datePart, local.time().toString(QStringLiteral("HH:mm")));
}

QRect TrackRowDelegate::gripRect(const QRect& rowRect) const
{
    return QRect(rowRect.right() + 1 - kGripEdge - kGripWidth, rowRect.center().y() + 1 - kGripHeight / 2, kGripWidth,
        kGripHeight);
}

QRect TrackRowDelegate::gripHitRect(const QRect& itemRect) const
{
    const QRect row = insetRow(itemRect);
    const QRect grip = gripRect(row);
    return QRect(grip.left() - kGripSlack, row.top(), grip.width() + 2 * kGripSlack, row.height());
}

void TrackRowDelegate::cancelPress() { pressedIndex_ = QPersistentModelIndex(); }

void TrackRowDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    paintRow(painter, option, index, false);
}

void TrackRowDelegate::paintLifted(
    QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    paintRow(painter, option, index, true);
}

void TrackRowDelegate::paintRow(
    QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, bool lifted) const
{
    const Track track = index.data(TrackListModel::TrackRole).value<Track>();
    const Theme::Palette& pal = Theme::palette();

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);

    const bool isCurrentTrack = !currentTrackId_.isEmpty() && track.id == currentTrackId_
        && (queueList_ ? index.data(TrackListModel::IsCurrentRole).toBool()
                       : index.data(TrackListModel::SourceIdRole).toString() == currentSourceId_);
    const bool selected = !lifted && (option.state & QStyle::State_Selected);
    const bool hovered = !lifted && (option.state & QStyle::State_MouseOver);
    const qreal playStart = isCurrentTrack ? playStartProgress(option.widget) : 1.0;

    // Selected and playing render identically per the design system's
    // States table (surface-400 + accent text/icon) — this app has no
    // persistent multi-select browsing UX beyond single-click activation,
    // so the two concepts reading the same way is not a meaningful loss.
    const QRect rect = insetRow(option.rect);
    // Rounded only when the row floats inside the view with margins around
    // it (setRowInsets(), e.g. the sheet): there the fill reads as a card.
    // A row spanning the view's full width (the main list) gets square
    // corners — rounding them against the view's own edges looks chipped.
    const int radius = (insetLeft_ > 0 || insetRight_ > 0) ? Theme::Radius::md : 0;
    if (lifted) {
        // The view has painted the surface under it.
    } else if (selected || isCurrentTrack) {
        fillRoundedRect(painter, rect, Theme::selectedFill(pal.surface0), radius);
    } else if (hovered) {
        fillRoundedRect(painter, rect, Theme::hoverFill(pal.surface0), radius);
    }
    // A track that has just started flashes accent and settles into the
    // playing fill: the answer to the click (or the next track arriving).
    if (playStart < 1.0 && !lifted) {
        QColor flash = pal.accent;
        flash.setAlphaF(kPlayFlashAlpha * (1.0 - QEasingCurve(QEasingCurve::OutCubic).valueForProgress(playStart)));
        fillRoundedRect(painter, rect, flash, radius);
    }

    if (isCurrentTrack && !lifted)
        Theme::paintAccentStrip(painter, rect, Qt::LeftEdge);

    if (!lifted && (option.state & QStyle::State_HasFocus) && Theme::focusVisible(option.widget))
        Theme::paintFocusRing(painter, QRectF(rect).adjusted(1, 1, -1, -1), radius > 0 ? radius : Theme::Radius::sm);

    const int margin = (rect.height() - kThumbSize) / 2;
    const QRect thumb = thumbRect(rect);

    // A track the source couldn't play is dimmed: it is skipped, not broken.
    const bool unavailable = index.data(TrackListModel::UnavailableRole).toBool();
    // What has played is dimmed too, but the two don't multiply.
    const qreal rowOpacity
        = queueList_ && !unavailable && index.data(ViewModel::ActiveTracks::PlayedRole).toBool() ? kPlayedOpacity : 1.0;

    painter->setOpacity(rowOpacity);
    paintThumb(painter, thumb, track.coverUrl.value_or(QString()),
        index.data(TrackListModel::SourceIdRole).toString() + track.id, option.widget);
    painter->setOpacity(1.0);

    // Hover-only play button, drawn over the cover thumbnail (the
    // Spotify/YouTube Music convention) rather than as a separate widget —
    // requires the view to have mouse tracking on for State_MouseOver to be
    // set at all (see MainWindow.cpp). editorEvent() below hit-tests clicks
    // against the same thumbRect(). On the playing row the bars sit there
    // instead, white over a dark scrim like on mobile, and give way to the
    // play button while hovered. Only while it plays: bars standing still
    // over a paused or not yet started track read as stuck, so the cover
    // shows plain, as on mobile.
    const bool showsBars = isCurrentTrack && playing_;
    const bool pressed = hovered && pressedIndex_.isValid() && pressedIndex_ == index;
    const qreal pulse = pulseProgress(index, option.widget);
    const qreal button = playButtonProgress(index, hovered, option.widget);
    if (button > 0.0 || showsBars || pulse >= 0.0) {
        painter->save();
        QPainterPath clip;
        clip.addRoundedRect(thumb, Theme::Radius::coverArtSm, Theme::Radius::coverArtSm);
        painter->setClipPath(clip);
        // The scrim fades with the button; on the playing row it's there
        // anyway, under the bars. None for a pulse alone (the pointer has
        // left a row that isn't playing): the flash goes over the cover.
        const int buttonScrim = pressed ? kPressedScrimAlpha : kScrimAlpha;
        const int baseScrim = showsBars ? kPlayingScrimAlpha : 0;
        const int scrimAlpha = qRound(baseScrim + (buttonScrim - baseScrim) * button);
        if (scrimAlpha > 0)
            painter->fillRect(thumb, QColor(0, 0, 0, scrimAlpha));

        // The bars give way to the button as it fades in, and come back as
        // it fades out.
        if (showsBars && button < 1.0) {
            painter->setOpacity(1.0 - button);
            paintEqualizer(painter, thumb, clock_.elapsed(), playStart);
            painter->setOpacity(1.0);
            scheduleEqualizer(option.widget, thumb);
        }
        if (button > 0.0) {
            // Always white: it sits over the fixed dark scrim above, not
            // over a theme surface — a theme token like Ink turns
            // near-black in the light theme and vanishes against the scrim.
            const int side = pressed ? kPressedIconSize : kPlayIconSize;
            const QIcon playIcon = Theme::iconWithColor(QStringLiteral("play_arrow"), QColor(255, 255, 255), side);
            const QRect iconRect(thumb.center().x() - side / 2 + 1, thumb.center().y() - side / 2 + 1, side, side);
            painter->setOpacity(button);
            playIcon.paint(painter, iconRect, Qt::AlignCenter, QIcon::Normal, QIcon::On);
            painter->setOpacity(1.0);
        }
        // The pulse of a pressed play: a white flash over the cover and a
        // ring widening out from the button, both fading as they go.
        if (pulse >= 0.0) {
            const qreal eased = QEasingCurve(QEasingCurve::OutCubic).valueForProgress(pulse);
            const qreal fade = 1.0 - eased;
            painter->fillRect(thumb, QColor(255, 255, 255, qRound(90 * fade)));
            const qreal radiusFrom = kPlayIconSize / 2.0;
            const qreal radiusTo = kThumbSize * 0.75;
            const qreal ring = radiusFrom + (radiusTo - radiusFrom) * eased;
            painter->setBrush(Qt::NoBrush);
            painter->setPen(QPen(QColor(255, 255, 255, qRound(220 * fade)), 2.0));
            painter->drawEllipse(QRectF(thumb).center(), ring, ring);
        }
        painter->restore();
    }

    QColor textColor = (selected || isCurrentTrack) ? pal.accent : pal.ink;
    QColor secondaryColor = pal.inkSecondary;
    if (unavailable) {
        textColor.setAlphaF(kUnavailableAlpha);
        secondaryColor.setAlphaF(kUnavailableAlpha);
    }

    const QFont titleFont = Theme::font(Theme::TextStyle::Title, option.font);
    const QFont secondaryFont = Theme::font(Theme::TextStyle::BodySecondary, option.font);
    const QFont captionFont = Theme::tabularFont(Theme::TextStyle::Caption, option.font);
    const QFontMetrics titleMetrics(titleFont);
    const QFontMetrics secondaryMetrics(secondaryFont);
    const QFontMetrics captionMetrics(captionFont);

    // Not every list a source has comes with durations.
    const QString durationText = track.durationMs > 0 ? formatDuration(track.durationMs) : QString();
    const int durationWidth = captionMetrics.horizontalAdvance(durationText);

    // History rows (see TrackListModel::PlayedAtRole) get a second stacked
    // label here, mirroring the title/artist stack on the left — mixing in
    // an invalid QDateTime for a non-history row is exactly what leaves
    // playedAtText empty and this whole block a no-op. (When a track was
    // last played in general is on its hover card — see TrackHoverCard.)
    const QDateTime playedAt = index.data(TrackListModel::PlayedAtRole).toDateTime();
    const QString playedAtText = playedAt.isValid() ? formatPlayedAt(playedAt) : QString();
    const int playedAtWidth = playedAtText.isEmpty() ? 0 : captionMetrics.horizontalAdvance(playedAtText);
    const int rightColumnWidth = qMax(durationWidth, playedAtWidth);
    // Everything right of the texts is placed from here.
    const int columnRight = rect.right() - (queueList_ ? kGripReserve + margin : margin);

    painter->setOpacity(rowOpacity);

    // Liked / disliked badge, left of the right column.
    const bool liked = index.data(TrackListModel::LikedRole).toBool();
    const bool disliked = !liked && index.data(TrackListModel::DislikedRole).toBool();
    const int badgeReserve = (liked || disliked) ? kBadgeSize + kColumnGap : 0;
    if (liked || disliked) {
        const QRect badgeRect(columnRight - rightColumnWidth - badgeReserve + 1, rect.center().y() - kBadgeSize / 2,
            kBadgeSize, kBadgeSize);
        Theme::icon(liked ? QStringLiteral("favorite") : QStringLiteral("heart_off"),
            liked ? Theme::IconColor::Accent : Theme::IconColor::InkTertiary, kBadgeSize)
            .paint(painter, badgeRect);
    }

    // A dot for a track that's downloaded — it starts at once, and plays
    // without the network — left of the badge.
    const int cachedReserve = index.data(TrackListModel::CachedRole).toBool() ? kCachedDotSize + kColumnGap : 0;
    if (cachedReserve > 0) {
        QColor dot = pal.accent;
        dot.setAlphaF(kDownloadedAlpha);
        painter->setPen(Qt::NoPen);
        painter->setBrush(dot);
        painter->drawEllipse(QRectF(columnRight - rightColumnWidth - badgeReserve - cachedReserve + 1,
            rect.center().y() + 0.5 - kCachedDotSize / 2.0, kCachedDotSize, kCachedDotSize));
    }

    const QString sourceIconPath = index.data(TrackListModel::SourceIconPathRole).toString();
    const int sourceReserve = sourceIconPath.isEmpty() ? 0 : kBadgeSize + kColumnGap;
    if (sourceReserve > 0) {
        const QRect iconRect(columnRight - rightColumnWidth - badgeReserve - cachedReserve - sourceReserve + 1,
            rect.center().y() - kBadgeSize / 2, kBadgeSize, kBadgeSize);
        Theme::iconFromFile(sourceIconPath, Theme::IconColor::InkSecondary, kBadgeSize).paint(painter, iconRect);
    }

    // A video, not a release of the service: left of the source's icon.
    const int videoReserve = index.data(TrackListModel::IsVideoRole).toBool() ? kBadgeSize + kColumnGap : 0;
    if (videoReserve > 0) {
        const QRect iconRect(
            columnRight - rightColumnWidth - badgeReserve - cachedReserve - sourceReserve - videoReserve + 1,
            rect.center().y() - kBadgeSize / 2, kBadgeSize, kBadgeSize);
        Theme::icon(QStringLiteral("videocam"), Theme::IconColor::InkSecondary, kBadgeSize).paint(painter, iconRect);
    }

    const int textLeft = thumb.right() + margin;
    const int textRight
        = columnRight - rightColumnWidth - badgeReserve - cachedReserve - sourceReserve - videoReserve - margin;

    // ...and while it downloads, a thin line along the bottom of the row,
    // as far as it has got.
    const QVariant downloadProgress = index.data(TrackListModel::DownloadProgressRole);
    if (downloadProgress.isValid()) {
        QColor line = pal.accent;
        line.setAlphaF(kDownloadedAlpha);
        const qreal lineHeight = Theme::Metrics::sliderGrooveHeight - 1;
        const qreal fullWidth = columnRight - textLeft;
        painter->setPen(Qt::NoPen);
        painter->setBrush(line);
        painter->drawRoundedRect(QRectF(textLeft, rect.bottom() - lineHeight,
                                     fullWidth * qBound(0.0, downloadProgress.toDouble(), 1.0), lineHeight),
            lineHeight / 2, lineHeight / 2);
    }
    const QRect titleRect(textLeft, rect.top() + margin - 2, textRight - textLeft, titleMetrics.height());
    const QRect artistRect(textLeft, titleRect.bottom(), textRight - textLeft, secondaryMetrics.height());

    QString artistNames;
    for (int i = 0; i < track.artists.size(); ++i) {
        if (i > 0)
            artistNames += QStringLiteral(", ");
        artistNames += track.artists[i].name;
    }

    painter->setPen(textColor);
    painter->setFont(titleFont);
    painter->drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft,
        titleMetrics.elidedText(track.title, Qt::ElideRight, titleRect.width()));

    painter->setPen(secondaryColor);
    painter->setFont(secondaryFont);
    painter->drawText(artistRect, Qt::AlignVCenter | Qt::AlignLeft,
        secondaryMetrics.elidedText(artistNames, Qt::ElideRight, artistRect.width()));

    painter->setFont(captionFont);
    painter->setPen(secondaryColor);
    if (!playedAtText.isEmpty()) {
        const QRect playedAtRect(
            columnRight - rightColumnWidth, rect.top() + margin - 2, rightColumnWidth, captionMetrics.height());
        const QRect durationRect2(
            columnRight - rightColumnWidth, playedAtRect.bottom(), rightColumnWidth, captionMetrics.height());
        painter->drawText(playedAtRect, Qt::AlignVCenter | Qt::AlignRight, playedAtText);
        painter->drawText(durationRect2, Qt::AlignVCenter | Qt::AlignRight, durationText);
    } else {
        const QRect durationRect(columnRight - durationWidth, rect.top(), durationWidth, rect.height());
        painter->drawText(durationRect, Qt::AlignVCenter | Qt::AlignRight, durationText);
    }

    painter->setOpacity(1.0);
    if (queueList_ && (lifted || (gripsEnabled_ && hovered))
        && index.data(ViewModel::ActiveTracks::EditableRole).toBool()) {
        const QRect grip = gripRect(rect);
        painter->setPen(Qt::NoPen);
        painter->setBrush(pal.inkTertiary);
        painter->drawRoundedRect(QRectF(grip.left(), grip.top(), grip.width(), kGripLine), 1, 1);
        painter->drawRoundedRect(QRectF(grip.left(), grip.bottom() + 1 - kGripLine, grip.width(), kGripLine), 1, 1);
    }

    painter->restore();
}

QSize TrackRowDelegate::sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const { return QSize(0, kRowHeight); }

bool TrackRowDelegate::editorEvent(
    QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option, const QModelIndex& index)
{
    const auto repaintRow = [&option]() {
        if (option.widget != nullptr)
            paintTarget(option.widget)->update(option.rect);
    };
    if (event->type() == QEvent::MouseButtonPress) {
        auto* mouseEvent = static_cast<QMouseEvent*>(event);
        if (mouseEvent->button() == Qt::LeftButton && thumbRect(insetRow(option.rect)).contains(mouseEvent->pos())) {
            pressedIndex_ = index;
            repaintRow();
        }
    } else if (event->type() == QEvent::MouseButtonRelease) {
        auto* mouseEvent = static_cast<QMouseEvent*>(event);
        if (pressedIndex_.isValid()) {
            // Released anywhere: the button is no longer held. Its own
            // row repaints with it, wherever the release landed.
            if (option.widget != nullptr && pressedIndex_ != index) {
                if (auto* view = qobject_cast<const QAbstractItemView*>(option.widget))
                    view->viewport()->update(view->visualRect(pressedIndex_));
            }
            pressedIndex_ = QPersistentModelIndex();
            repaintRow();
        }
        if (mouseEvent->button() == Qt::LeftButton && thumbRect(insetRow(option.rect)).contains(mouseEvent->pos())) {
            pulseIndex_ = index;
            pulseStartMs_ = clock_.elapsed();
            repaintRow(); // the pulse keeps itself going from paint()
            emit playRequested(index);
            return true;
        }
    }
    return QStyledItemDelegate::editorEvent(event, model, option, index);
}

} // namespace Ui
