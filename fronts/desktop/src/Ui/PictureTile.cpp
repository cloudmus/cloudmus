#include "PictureTile.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QVariantAnimation>

#include "CoverArtCache.h"
#include "FocusRing.h"
#include "GeneratedCoverArt.h"
#include "Icons.h"
#include "Radius.h"
#include "Spacing.h"
#include "TextLayout.h"
#include "ThemedToolTip.h"
#include "Tokens.h"
#include "Typography.h"

namespace Ui {

namespace {
static_assert(PictureTile::padding == Theme::Spacing::space2);
constexpr int kSide = 112;
constexpr int kFadeMs = 250;

QFont titleFont() { return Theme::font(Theme::TextStyle::BodySecondary); }
QFont captionFont() { return Theme::font(Theme::TextStyle::Caption); }

void paintPicture(QPainter& painter, const QRect& rect, qreal radius, const QPixmap& pixmap)
{
    painter.save();
    QPainterPath clip;
    clip.addRoundedRect(rect, radius, radius);
    painter.setClipPath(clip);
    painter.drawPixmap(rect, pixmap);
    painter.restore();
}
} // namespace

PictureTile::PictureTile(Covers::CoverArtCache* coverCache, const QString& title, const QString& caption,
    const QString& url, const QString& symbol, bool round, QWidget* parent)
    : QAbstractButton(parent)
    , coverCache_(coverCache)
    , caption_(caption)
    , url_(url)
    , symbol_(symbol)
    , round_(round)
    , fade_(new QVariantAnimation(this))
{
    setText(title);
    setAccessibleName(caption.isEmpty() ? title : title + QStringLiteral(", ") + caption);
    setToolTip(plainToolTip(title));
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover);
    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this,
        [this](const QPoint& pos) { emit menuRequested(mapToGlobal(pos)); });
    fade_->setDuration(kFadeMs);
    fade_->setStartValue(0.0);
    fade_->setEndValue(1.0);
    connect(fade_, &QVariantAnimation::valueChanged, this, qOverload<>(&QWidget::update));
    connect(coverCache_, &Covers::CoverArtCache::pixmapReady, this, [this](const QString& ready) {
        if (ready != url_)
            return;
        if (waiting_) {
            waiting_ = false;
            fade_->start();
        }
        update();
    });
}

void PictureTile::setBadgeIconPath(const QString& path)
{
    if (badgeIconPath_ == path)
        return;
    badgeIconPath_ = path;
    update();
}

void PictureTile::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        click();
        return;
    }
    QAbstractButton::keyPressEvent(event);
}

void PictureTile::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::MiddleButton) {
        middlePressed_ = true;
        event->accept();
        return;
    }
    QAbstractButton::mousePressEvent(event);
}

void PictureTile::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::MiddleButton) {
        if (middlePressed_ && !url_.isEmpty() && rect().contains(event->position().toPoint()))
            emit imageRequested(QRect(mapTo(window(), QPoint(padding, padding)), QSize(kSide, kSide)));
        middlePressed_ = false;
        event->accept();
        return;
    }
    QAbstractButton::mouseReleaseEvent(event);
}

QSize PictureTile::sizeHint() const
{
    return { kSide + 2 * padding,
        kSide + 3 * padding + QFontMetrics(titleFont()).lineSpacing() * (round_ ? 1 : 2)
            + (round_ ? 0 : QFontMetrics(captionFont()).lineSpacing()) };
}

void PictureTile::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const Theme::Palette& pal = Theme::palette();
    if (underMouse()) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(Theme::hoverFill(pal.surface0));
        painter.drawRoundedRect(rect(), Theme::Radius::md, Theme::Radius::md);
    }
    if (Theme::focusVisible(this))
        Theme::paintFocusRing(&painter, rect(), Theme::Radius::md);

    const QRect picture(padding, padding, kSide, kSide);
    const qreal radius = round_ ? kSide / 2.0 : Theme::Radius::md;
    const QPixmap cover = url_.isEmpty()
        ? QPixmap()
        : coverCache_->pixmap(url_, picture.size(), Covers::CoverArtCache::Fit::Crop);
    const bool fading = fade_->state() == QAbstractAnimation::Running;
    // What's shown: the cache's answer, or — when it has none, having let
    // the pixmap go — the cover it answered last time. The placeholder and
    // the fade-in are only for a cover never shown yet.
    if (!cover.isNull())
        cover_ = cover;
    const QPixmap& shown = cover.isNull() ? cover_ : cover;
    if (shown.isNull() || fading) {
        if (generated_.isNull())
            generated_ = generateCoverPlaceholder(text(), picture.size() * devicePixelRatioF());
        paintPicture(painter, picture, radius, generated_);
    }
    if (shown.isNull()) {
        waiting_ = !url_.isEmpty();
    } else {
        painter.setOpacity(fading ? fade_->currentValue().toReal() : 1.0);
        paintPicture(painter, picture, radius, shown);
        painter.setOpacity(1.0);
    }
    // One that has a picture only waits for it: no icon to flash by.
    if (url_.isEmpty() && !symbol_.isEmpty()) {
        constexpr int kGlyph = kSide / 3;
        QRect glyph(0, 0, kGlyph, kGlyph);
        glyph.moveCenter(picture.center());
        Theme::iconFromFile(QStringLiteral(":/icons/symbols/%1.svg").arg(symbol_), QColor(255, 255, 255, 235), kGlyph)
            .paint(&painter, glyph);
    }

    if (!badgeIconPath_.isEmpty()) {
        constexpr int side = 24;
        const QRect badge(picture.right() - side, picture.bottom() - side, side, side);
        painter.setPen(Qt::NoPen);
        painter.setBrush(pal.surface0);
        painter.drawEllipse(badge);
        Theme::iconFromFile(badgeIconPath_, Theme::IconColor::Ink, 16)
            .paint(&painter, badge.adjusted(4, 4, -4, -4));
    }

    const Qt::Alignment align = round_ ? Qt::AlignHCenter : Qt::AlignLeft;
    const int maxLines = round_ ? 1 : 2;
    const QRect textRect(padding, picture.bottom() + 1 + padding, kSide, height());
    painter.setPen(pal.ink);
    TextLayout::drawWrapped(painter, titleFont(), textRect, align, text(), maxLines);
    if (!caption_.isEmpty()) {
        painter.setPen(pal.inkSecondary);
        TextLayout::drawWrapped(painter, captionFont(),
            textRect.translated(0, TextLayout::wrappedHeight(titleFont(), text(), kSide, maxLines)), align, caption_,
            1);
    }
}

} // namespace Ui
