#include "SlideDeck.h"

#include <QKeyEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QWheelEvent>
#include <QtMath>

#include <algorithm>
#include <cmath>

#include "Art.h"
#include "Debounce.h"
#include "GeneratedCoverArt.h"
#include "Spacing.h"
#include "TextLayout.h"
#include "Typography.h"

namespace Ui {

namespace {

// As the hero's: the old one stays under the new one until it's covered.
const TransitionEffect kBackgroundEnter { 500, QEasingCurve::InOutQuad, { 0.0, 1.0 } };
const TransitionEffect kBackgroundExit { 500, QEasingCurve::Linear, { 1.0, 1.0 } };

// In a space of the usual size (the introduction's window); a larger one has
// it all larger, up to kMaxZoom, a smaller one smaller. Below kMinZoom the
// words would no longer fit, or read.
constexpr QSizeF kUsualSize(960, 640);
constexpr qreal kMaxZoom = 1.6;
constexpr qreal kMinZoom = 0.62;
// What a deck in a dialog opens at, before its user stretches it.
constexpr qreal kHintZoom = 0.68;
// No smaller than this, zoomed out.
constexpr int kMinTextPixelSize = 14;
constexpr int kMaxArtSide = 460;
constexpr int kMaxWordsWidth = 460;
constexpr int kTitlePixelSize = 30;
constexpr int kTextPixelSize = 17;
// The words are never cut: a slide's own length decides how many lines.
constexpr int kNoLineLimit = 1000;
constexpr int kWordsSpacing = Theme::Spacing::space3;
constexpr qreal kDot = 8;
constexpr qreal kDash = 22;
constexpr qreal kDotGap = 8;

// All soft: no need of every pixel, and quicker to make.
constexpr qreal kBackgroundScale = 0.5;

} // namespace

SlideDeck::SlideDeck(QWidget* parent)
    : QWidget(parent)
    , background_(this, kBackgroundEnter, kBackgroundExit)
    , margin_(Theme::Spacing::space6)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    titleFont_ = Theme::font(Theme::TextStyle::Display, font());
    textFont_ = Theme::font(Theme::TextStyle::Body, font());

    regenerate_ = new Timing::Debounce(200, [this]() { refreshBackground(/*animate=*/false); }, this);
    glide_.setEasingCurve(QEasingCurve::OutCubic);
    connect(&glide_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        position_ = value.toReal();
        placePage();
        update();
    });
    connect(&glide_, &QVariantAnimation::finished, this, &SlideDeck::syncTicker);
    connect(&ticker_, &AmbientTicker::frame, this, [this]() {
        time_ += clock_.restart();
        update(artRect());
    });
}

QSize SlideDeck::minimumDeckSize() { return (kUsualSize * kMinZoom).toSize(); }

void SlideDeck::setArtPainter(ArtPainter painter)
{
    artPainter_ = std::move(painter);
    syncTicker();
    update();
}

void SlideDeck::setSlides(QList<Slide> slides)
{
    slides_ = std::move(slides);
    current_ = std::clamp(current_, 0, std::max(0, pageCount() - 1));
    glide_.stop();
    position_ = current_;
    relayout();
    if (isVisible())
        refreshBackground(/*animate=*/false);
    syncButtons();
    syncTicker();
    notifyLast();
}

void SlideDeck::setLastPage(QWidget* page)
{
    if (lastPage_ == page)
        return;
    if (lastPage_ != nullptr) {
        lastPage_->hide();
        lastPage_->setParent(nullptr);
    }
    lastPage_ = page;
    if (page != nullptr) {
        page->setParent(this);
        page->hide();
    }
    current_ = std::clamp(current_, 0, std::max(0, pageCount() - 1));
    glide_.stop();
    position_ = current_;
    relayout();
    syncButtons();
    syncTicker();
    notifyLast();
}

void SlideDeck::setInsets(int top, int bottom)
{
    topInset_ = top;
    bottomInset_ = bottom;
    relayout();
}

void SlideDeck::setMargin(int margin)
{
    margin_ = margin;
    relayout();
}

void SlideDeck::setCornerRadius(int radius)
{
    cornerRadius_ = radius;
    // Its corners are the parent's to show.
    setAttribute(Qt::WA_OpaquePaintEvent, radius == 0);
    update();
}

void SlideDeck::setNavigationButtons(bool show)
{
    if (show == (back_ != nullptr))
        return;
    if (!show) {
        delete back_;
        delete next_;
        back_ = next_ = nullptr;
    } else {
        for (QPushButton** button : { &back_, &next_ }) {
            *button = new QPushButton(this);
            (*button)->setProperty("variant", "auraQuiet");
            (*button)->setFont(Theme::font(Theme::TextStyle::Button));
            // Enter is the dialog's own default button's, not these.
            (*button)->setAutoDefault(false);
        }
        back_->setObjectName(QStringLiteral("slideDeckBack"));
        next_->setObjectName(QStringLiteral("slideDeckNext"));
        connect(back_, &QPushButton::clicked, this, &SlideDeck::previous);
        connect(next_, &QPushButton::clicked, this, &SlideDeck::next);
        syncButtons();
    }
    relayout();
}

void SlideDeck::watchKeys(QWidget* widget) { widget->installEventFilter(this); }

int SlideDeck::pageCount() const { return int(slides_.size()) + (lastPage_ != nullptr ? 1 : 0); }

void SlideDeck::goTo(int page, bool animate)
{
    page = std::clamp(page, 0, std::max(0, pageCount() - 1));
    if (page == current_) {
        // At rest where it is, whatever it was gliding to.
        if (!animate && position_ != current_)
            showCurrent(false);
        return;
    }
    current_ = page;
    showCurrent(animate && isVisible());
    emit currentChanged();
    notifyLast();
}

void SlideDeck::notifyLast()
{
    const bool last = pageCount() > 0 && onLast();
    if (last && !lastNotified_)
        emit lastPageReached();
    lastNotified_ = last;
}

void SlideDeck::showCurrent(bool animate)
{
    syncButtons();
    const qreal target = current_;
    glide_.stop();
    if (animate) {
        glide_.setStartValue(position_);
        glide_.setEndValue(target);
        glide_.setDuration(qRound(320 + 380 * std::min(1.0, std::abs(target - position_))));
        glide_.start();
    } else {
        position_ = target;
        placePage();
        update();
    }
    if (isVisible())
        refreshBackground(animate);
    syncTicker();
}

void SlideDeck::prepare()
{
    relayout();
    refreshBackground(/*animate=*/false);
}

void SlideDeck::refreshBackground(bool animate)
{
    if (size().isEmpty() || slides_.isEmpty())
        return;
    // The notes keep the last slide's colors.
    const QString& seed = slides_[std::min(current_, int(slides_.size()) - 1)].seed;
    QPixmap* current = background_.current();
    if (current != nullptr && seed == backgroundSeed_ && current->size() == size())
        return;
    const QPixmap picture = generateMeshAuraGradientCover(seed, size(), kBackgroundScale);
    // The same one at a new size is no change to animate.
    if (current != nullptr && seed == backgroundSeed_) {
        *current = picture;
        update();
    } else {
        background_.show(picture, animate);
    }
    backgroundSeed_ = seed;
}

void SlideDeck::syncTicker()
{
    // A picture is in view: on a slide, or gliding off the last one.
    const bool moving = artPainter_ && isVisible() && isActiveWindow() && position_ < slides_.size();
    if (moving) {
        if (!isMoving()) {
            clock_.start();
            ticker_.start();
        }
    } else {
        ticker_.stop();
    }
}

void SlideDeck::syncButtons()
{
    if (back_ == nullptr)
        return;
    back_->setText(tr("Back"));
    next_->setText(tr("Next", "introduction"));
    back_->setVisible(current_ > 0);
    next_->setVisible(!onLast());
}

void SlideDeck::relayout()
{
    const int w = width();
    const int h = height();
    zoom_ = std::clamp(std::min(w / kUsualSize.width(), h / kUsualSize.height()), kMinZoom, kMaxZoom);
    titleFont_.setPixelSize(qRound(kTitlePixelSize * zoom_));
    textFont_.setPixelSize(std::max(kMinTextPixelSize, qRound(kTextPixelSize * zoom_)));

    arrange(w > h * 1.1);
    // Beside the picture they need a height of their own; under it, the
    // picture gives way.
    if (wide_ && !wordsFit_)
        arrange(false);
    placePage();
    update();
}

void SlideDeck::arrange(bool wide)
{
    const int w = width();
    const int h = height();
    wide_ = wide;
    const bool navigation = back_ != nullptr;

    const int top = topInset_ >= 0 ? topInset_ : margin_;
    // The row of the dots, and what is above it.
    int rowTop;
    qreal dotsY;
    int bottom;
    if (navigation) {
        const int buttonHeight = back_->sizeHint().height();
        rowTop = h - margin_ - buttonHeight;
        dotsY = rowTop + buttonHeight / 2.0;
        bottom = rowTop - Theme::Spacing::space4;
    } else {
        rowTop = h - (bottomInset_ >= 0 ? bottomInset_ : margin_);
        dotsY = rowTop - Theme::Spacing::space5 - kDot / 2;
        bottom = qFloor(dotsY - kDot / 2) - Theme::Spacing::space5;
    }

    columnX_ = wide ? w / 2 : margin_;
    columnWidth_ = w - columnX_ - margin_;
    const qreal dotsWidth = std::max(0, pageCount() - 1) * (kDot + kDotGap) + kDash;
    dots_ = QPointF(wide && !navigation ? columnX_ : columnX_ + (columnWidth_ - dotsWidth) / 2, dotsY);
    if (navigation) {
        back_->setGeometry(QRect(QPoint(columnX_, rowTop), back_->sizeHint()));
        next_->setGeometry(
            QRect(QPoint(columnX_ + columnWidth_ - next_->sizeHint().width(), rowTop), next_->sizeHint()));
    }
    page_ = QRect(margin_, top, std::max(0, w - 2 * margin_), std::max(0, bottom - top));

    const int wordsWidth = std::min(columnWidth_, qRound(kMaxWordsWidth * zoom_));
    const int need = wordsNeed(wordsWidth);
    qreal side;
    if (wide) {
        words_ = QRect(columnX_, top, wordsWidth, std::max(0, bottom - top));
        const int room = columnX_ - 2 * margin_;
        side = std::min({ (h - 2 * margin_) * 0.86, room * 0.9, kMaxArtSide * zoom_ });
        artCenter_ = QPointF(margin_ + room / 2.0, h / 2.0);
        wordsFit_ = need <= words_.height();
    } else {
        const int room = std::max(0, bottom - top);
        const int wordsHeight = std::max(qRound(room * 0.34), need);
        const int pictureRoom = std::max(0, room - wordsHeight);
        words_ = QRect((w - wordsWidth) / 2, top + room - wordsHeight, wordsWidth, wordsHeight);
        side = std::min({ (w - 2 * margin_) * 0.86, pictureRoom * (0.56 / 0.66), kMaxArtSide * zoom_ });
        artCenter_ = QPointF(w / 2.0, top + pictureRoom * 0.485);
        wordsFit_ = need <= room;
    }
    // In steps: each size is icons drawn anew and kept, and a window dragged
    // larger would go through them all.
    artSide_ = std::max(0, qFloor(side / 8) * 8);
}

void SlideDeck::placePage()
{
    if (lastPage_ == nullptr)
        return;
    const qreal offset = slides_.size() - position_;
    if (std::abs(offset) >= 1) {
        lastPage_->hide();
        return;
    }
    lastPage_->setGeometry(page_.translated(qRound(offset * width()), 0));
    lastPage_->show();
}

int SlideDeck::wordsNeed(int width) const
{
    int need = 0;
    for (const Slide& slide : slides_) {
        const int title = TextLayout::wrappedHeight(titleFont_, slide.title, width, kNoLineLimit);
        const int text = TextLayout::wrappedHeight(textFont_, slide.text, width, kNoLineLimit);
        need = std::max(need, title + kWordsSpacing + text);
    }
    return need;
}

QRect SlideDeck::column() const { return QRect(columnX_, 0, columnWidth_, height()); }

QRect SlideDeck::artRect() const
{
    const qreal reach = artSide_ * Intro::kArtReach;
    return QRectF(artCenter_.x() - reach, artCenter_.y() - reach, 2 * reach, 2 * reach).toAlignedRect();
}

QRectF SlideDeck::dotRect(int index) const
{
    const auto dotWidth = [this](int i) { return kDot + (kDash - kDot) * std::max(0.0, 1 - std::abs(i - position_)); };
    qreal x = dots_.x();
    for (int i = 0; i < index; ++i)
        x += dotWidth(i) + kDotGap;
    return { x, dots_.y() - kDot / 2, dotWidth(index), kDot };
}

QSize SlideDeck::sizeHint() const { return (kUsualSize * kHintZoom).toSize(); }

QSize SlideDeck::minimumSizeHint() const { return minimumDeckSize(); }

void SlideDeck::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    if (cornerRadius_ > 0) {
        QPainterPath shape;
        shape.addRoundedRect(rect(), cornerRadius_, cornerRadius_);
        painter.setClipPath(shape);
    }
    painter.fillRect(rect(), Qt::black);
    background_.forEach([&](const QPixmap& pixmap, const LayerState& state) {
        painter.setOpacity(state.opacity);
        painter.drawPixmap(rect(), pixmap);
    });
    painter.setOpacity(1);
    // Darker, for white to read over the brightest of colors — more so at the
    // bottom, under the words and the buttons.
    painter.fillRect(rect(), QColor(0, 0, 0, 56));
    QLinearGradient shade(0, height() / 2.0, 0, height());
    shade.setColorAt(0, QColor(0, 0, 0, 0));
    shade.setColorAt(1, QColor(0, 0, 0, 89));
    painter.fillRect(QRect(0, height() / 2, width(), height() - height() / 2), shade);

    const Qt::Alignment align = wide_ ? Qt::AlignLeft : Qt::AlignHCenter;
    for (int i = 0; i < slides_.size(); ++i) {
        // Off the middle, -1 .. 1: the picture lags behind the words.
        const qreal offset = i - position_;
        if (std::abs(offset) >= 1)
            continue;
        const Slide& slide = slides_[i];

        if (artPainter_) {
            painter.save();
            painter.setOpacity(std::max(0.0, 1 - std::abs(offset) * 1.4));
            painter.translate(artCenter_ + QPointF(offset * width() * 1.35, 0));
            const qreal scale = 1 - std::abs(offset) * 0.15;
            painter.scale(scale, scale);
            artPainter_(painter, i, artSide_, time_);
            painter.restore();
        }

        painter.save();
        painter.setOpacity(std::max(0.0, 1 - std::abs(offset) * 1.5));
        painter.translate(offset * width(), 0);
        const int titleHeight = TextLayout::wrappedHeight(titleFont_, slide.title, words_.width(), kNoLineLimit);
        const int textHeight = TextLayout::wrappedHeight(textFont_, slide.text, words_.width(), kNoLineLimit);
        const int block = titleHeight + kWordsSpacing + textHeight;
        // Beside the picture, level with its middle, as far as the dots let them.
        const int lowest = std::max(words_.top(), words_.bottom() + 1 - block);
        const int top = wide_ ? std::clamp(qRound(artCenter_.y() - block / 2.0), words_.top(), lowest) : words_.top();
        const QRect titleRect(words_.left(), top, words_.width(), titleHeight);
        const QRect textRect(words_.left(), top + titleHeight + kWordsSpacing, words_.width(), textHeight);
        for (const bool shadow : { true, false }) {
            painter.setPen(shadow ? QColor(0, 0, 0, 90) : QColor(Qt::white));
            const QPoint shift(0, shadow ? 1 : 0);
            TextLayout::drawWrapped(painter, titleFont_, titleRect.translated(shift), align, slide.title, kNoLineLimit);
            if (!shadow)
                painter.setPen(QColor(255, 255, 255, 230));
            TextLayout::drawWrapped(painter, textFont_, textRect.translated(shift), align, slide.text, kNoLineLimit);
        }
        painter.restore();
    }

    painter.setPen(Qt::NoPen);
    for (int i = 0; i < pageCount(); ++i) {
        const qreal shown = std::max(0.0, 1 - std::abs(i - position_));
        painter.setBrush(QColor::fromRgbF(1, 1, 1, 0.45 + 0.55 * shown));
        painter.drawRoundedRect(dotRect(i), kDot / 2, kDot / 2);
    }
}

void SlideDeck::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    relayout();
    // The first one right away; after that what's there stretches until the
    // size has settled.
    if (background_.current() == nullptr)
        refreshBackground(/*animate=*/false);
    else
        regenerate_->trigger();
}

void SlideDeck::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    // The buttons' sizes come from the stylesheet, polished only by now.
    relayout();
    refreshBackground(/*animate=*/false);
    // The window's coming to the front and leaving it.
    if (watchedWindow_ != window()) {
        if (watchedWindow_ != nullptr)
            watchedWindow_->removeEventFilter(this);
        watchedWindow_ = window();
        watchedWindow_->installEventFilter(this);
    }
    syncTicker();
}

void SlideDeck::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    syncTicker();
}

void SlideDeck::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) {
        syncButtons();
        relayout();
    }
}

// Nothing under the deck is reached through it.
void SlideDeck::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton)
        return;
    for (int i = 0; i < pageCount(); ++i) {
        if (dotRect(i).adjusted(-kDotGap / 2, -kDot, kDotGap / 2, kDot).contains(event->position())) {
            goTo(i);
            return;
        }
    }
}
void SlideDeck::mouseReleaseEvent(QMouseEvent*) { }
void SlideDeck::mouseDoubleClickEvent(QMouseEvent* event) { mousePressEvent(event); }
void SlideDeck::wheelEvent(QWheelEvent* event) { event->accept(); }

bool SlideDeck::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == watchedWindow_) {
        if (event->type() == QEvent::ActivationChange)
            syncTicker();
        return false;
    }
    // The owner's buttons': the override comes first, for a key that's also a
    // shortcut (a hotkey of the user's) to come here as a key instead.
    if (event->type() == QEvent::ShortcutOverride && handleKey(static_cast<QKeyEvent*>(event), /*act=*/false)) {
        event->accept();
        return true;
    }
    if (event->type() == QEvent::KeyPress && handleKey(static_cast<QKeyEvent*>(event), /*act=*/true))
        return true;
    return QWidget::eventFilter(watched, event);
}

bool SlideDeck::handleKey(QKeyEvent* event, bool act)
{
    if (event->modifiers() & ~Qt::KeypadModifier)
        return false;
    switch (event->key()) {
        case Qt::Key_Left:
            if (act)
                previous();
            return true;
        case Qt::Key_Right:
            if (act)
                next();
            return true;
        default:
            return false;
    }
}

} // namespace Ui
