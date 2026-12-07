#include "IntroductionOverlay.h"

#include <QKeyEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QStyle>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

#include "AnimatedPresenter.h"
#include "Art.h"
#include "Debounce.h"
#include "GeneratedCoverArt.h"
#include "Icons.h"
#include "Introduction.h"
#include "Spacing.h"
#include "TextLayout.h"
#include "Tokens.h"
#include "Typography.h"

namespace Ui {

namespace {

const TransitionEffect kEnter { 250, QEasingCurve::OutCubic, { 0.0, 1.0 } };
const TransitionEffect kExit { 250, QEasingCurve::InCubic, { 0.0, 1.04 } };
// As the hero's: the old one stays under the new one until it's covered.
const TransitionEffect kBackgroundEnter { 500, QEasingCurve::InOutQuad, { 0.0, 1.0 } };
const TransitionEffect kBackgroundExit { 500, QEasingCurve::Linear, { 1.0, 1.0 } };

constexpr int kMargin = Theme::Spacing::space6;
// In a window of the usual size; a larger one has it all larger, up to
// kMaxZoom, a smaller one smaller. Below kMinZoom the words would no longer
// fit, or read: the window isn't let any smaller while the slides are up.
// Painted, they have no layout to tell that size.
constexpr QSizeF kUsualWindow(960, 640);
constexpr qreal kMaxZoom = 1.6;
constexpr qreal kMinZoom = 0.62;
// No smaller than this, zoomed out.
constexpr int kMinTextPixelSize = 14;
constexpr int kMaxArtSide = 460;
constexpr int kMaxWordsWidth = 460;
constexpr int kMaxButtonWidth = 320;
constexpr int kTitlePixelSize = 30;
constexpr int kTextPixelSize = 17;
constexpr int kMaxLines = 4;
constexpr int kWordsSpacing = Theme::Spacing::space3;
constexpr qreal kDot = 8;
constexpr qreal kDash = 22;
constexpr qreal kDotGap = 8;

// All soft: no need of every pixel, and quicker to make.
constexpr qreal kBackgroundScale = 0.5;

// Intro::ArtContext::icon: the app's own icons, cached by Theme.
QImage artIcon(const QString& name, const QColor& color, int pixels)
{
    // Theme's sizes are logical, and the primary screen's ratio on top of
    // them: what comes out is at least as large as asked for.
    const auto image = [pixels](const QIcon& icon) { return icon.pixmap(QSize(pixels, pixels), 1.0).toImage(); };
    if (name == QLatin1String("logo"))
        return image(Theme::logoFromFile(QStringLiteral(":/icons/icons/logo.svg"), pixels));
    if (name == QLatin1String("cloud"))
        return image(Theme::iconFromFile(QStringLiteral(":/icons/icons/cloud.svg"), color, pixels));
    if (name.contains(QLatin1Char('/')))
        return image(Theme::iconFromFile(name, color, pixels));
    return image(Theme::iconWithColor(name, color, pixels));
}

} // namespace

IntroductionOverlay::IntroductionOverlay(
    App::Introduction& introduction, std::function<QStringList()> sourceIcons, QWidget* window)
    : QWidget(window)
    , introduction_(introduction)
    , sourceIcons_(std::move(sourceIcons))
    , slides_(Intro::slides(Intro::Device::Computer))
    , background_(this, kBackgroundEnter, kBackgroundExit)
{
    // Here, with every member made: it hides this widget, and hideEvent() uses them.
    presenter_ = new AnimatedPresenter(this, kEnter, kExit);
    setObjectName(QStringLiteral("introduction"));
    setGeometry(window->rect());
    setAttribute(Qt::WA_OpaquePaintEvent);
    titleFont_ = Theme::font(Theme::TextStyle::Display, font());
    textFont_ = Theme::font(Theme::TextStyle::Body, font());

    next_ = new QPushButton(this);
    next_->setObjectName(QStringLiteral("introductionNext"));
    next_->setProperty("variant", "aura");
    connect(next_, &QPushButton::clicked, this, &IntroductionOverlay::advance);
    skip_ = new QPushButton(this);
    skip_->setObjectName(QStringLiteral("introductionSkip"));
    skip_->setProperty("variant", "auraQuiet");
    connect(skip_, &QPushButton::clicked, &introduction_, &App::Introduction::close);
    for (QPushButton* button : { next_, skip_ }) {
        button->setFont(Theme::font(Theme::TextStyle::Button));
        button->installEventFilter(this);
    }

    window->installEventFilter(this); // for its coming to the front and leaving it

    regenerate_ = new Timing::Debounce(200, [this]() { refreshBackground(/*animate=*/false); }, this);
    glide_.setEasingCurve(QEasingCurve::OutCubic);
    connect(&glide_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        position_ = value.toReal();
        update();
    });
    connect(&ticker_, &AmbientTicker::frame, this, [this]() {
        time_ += clock_.restart();
        update(artRect());
    });

    connect(&introduction_, &App::Introduction::currentChanged, this, [this]() { showCurrent(isVisible()); });
    connect(&introduction_, &App::Introduction::openChanged, this, [this]() { syncOpen(/*animate=*/true); });
    connect(presenter_, &AnimatedPresenter::presented, this, [this]() { next_->setFocus(); });
    connect(presenter_, &AnimatedPresenter::dismissed, this, &IntroductionOverlay::dismissed);
    showCurrent(/*animate=*/false);
    // A new window with them up already: at the launch, or in place of another.
    syncOpen(/*animate=*/false);
}

bool IntroductionOverlay::isPresented() const { return presenter_->isPresented(); }

void IntroductionOverlay::syncOpen(bool animate)
{
    if (!introduction_.isOpen()) {
        presenter_->dismiss();
        // Back to what the window's own layout needs.
        parentWidget()->setMinimumSize(0, 0);
        return;
    }
    // Before they're presented, at the size the window has then.
    parentWidget()->setMinimumSize((kUsualWindow * kMinZoom).toSize().expandedTo(parentWidget()->minimumSizeHint()));
    setGeometry(parentWidget()->rect());
    showCurrent(/*animate=*/false);
    refreshBackground(/*animate=*/false);
    presenter_->present(animate);
}

void IntroductionOverlay::advance()
{
    if (!introduction_.onLast()) {
        introduction_.next();
        return;
    }
    emit started();
    introduction_.close();
}

void IntroductionOverlay::showCurrent(bool animate)
{
    const bool last = introduction_.onLast();
    next_->setText(last ? tr("Get started") : tr("Next", "introduction"));
    skip_->setText(last ? tr("Not now") : tr("Skip"));
    if (next_->property("accent").toBool() != last) {
        next_->setProperty("accent", last);
        // A stylesheet looks at a property only as it's polished.
        next_->style()->unpolish(next_);
        next_->style()->polish(next_);
    }
    relayout();

    const qreal target = introduction_.current();
    glide_.stop();
    if (animate) {
        glide_.setStartValue(position_);
        glide_.setEndValue(target);
        glide_.setDuration(qRound(320 + 380 * std::min(1.0, std::abs(target - position_))));
        glide_.start();
        refreshBackground(/*animate=*/true);
    } else {
        position_ = target;
        update();
    }
}

void IntroductionOverlay::refreshBackground(bool animate)
{
    if (!introduction_.isOpen() || size().isEmpty())
        return;
    const QString& seed = slides_[introduction_.current()].seed;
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

void IntroductionOverlay::syncTicker()
{
    if (isVisible() && isActiveWindow()) {
        if (!ticker_.isRunning()) {
            clock_.start();
            ticker_.start();
        }
    } else {
        ticker_.stop();
    }
}

void IntroductionOverlay::relayout()
{
    const int w = width();
    const int h = height();
    wide_ = w > h * 1.1;
    const qreal zoom = std::clamp(std::min(w / kUsualWindow.width(), h / kUsualWindow.height()), kMinZoom, kMaxZoom);
    titleFont_.setPixelSize(qRound(kTitlePixelSize * zoom));
    textFont_.setPixelSize(std::max(kMinTextPixelSize, qRound(kTextPixelSize * zoom)));

    const QSize skipSize = skip_->sizeHint();
    skip_->setGeometry(QRect(QPoint(w - skipSize.width() - Theme::Spacing::space4, Theme::Spacing::space4), skipSize));
    const int top = skip_->geometry().bottom() + Theme::Spacing::space2;

    const int columnX = wide_ ? w / 2 : kMargin;
    const int columnWidth = w - columnX - kMargin;
    const int buttonWidth = std::min(columnWidth, kMaxButtonWidth);
    const int buttonHeight = next_->sizeHint().height();
    next_->setGeometry(wide_ ? columnX : (w - buttonWidth) / 2, h - kMargin - buttonHeight, buttonWidth, buttonHeight);

    const qreal dotsWidth = (slides_.size() - 1) * (kDot + kDotGap) + kDash;
    dots_ = QPointF(wide_ ? columnX : (w - dotsWidth) / 2, next_->y() - Theme::Spacing::space5 - kDot / 2);
    const int bottom = qFloor(dots_.y() - kDot / 2) - Theme::Spacing::space5;

    const int wordsWidth = std::min(columnWidth, qRound(kMaxWordsWidth * zoom));
    qreal side;
    if (wide_) {
        words_ = QRect(columnX, top, wordsWidth, std::max(0, bottom - top));
        const int room = columnX - 2 * kMargin;
        side = std::min({ (h - 2 * kMargin) * 0.86, room * 0.9, kMaxArtSide * zoom });
        artCenter_ = QPointF(kMargin + room / 2.0, h / 2.0);
    } else {
        const int room = std::max(0, bottom - top);
        words_ = QRect((w - wordsWidth) / 2, top + qRound(room * 0.66), wordsWidth, qRound(room * 0.34));
        side = std::min({ (w - 2 * kMargin) * 0.86, room * 0.56, kMaxArtSide * zoom });
        artCenter_ = QPointF(w / 2.0, top + room * 0.32);
    }
    // In steps: each size is icons drawn anew and kept, and a window dragged
    // larger would go through them all.
    artSide_ = std::max(0, qFloor(side / 8) * 8);
    update();
}

bool IntroductionOverlay::wordsFit() const
{
    return std::all_of(slides_.cbegin(), slides_.cend(), [this](const Intro::Slide& slide) {
        const int title = TextLayout::wrappedHeight(titleFont_, slide.title, words_.width(), kMaxLines);
        const int text = TextLayout::wrappedHeight(textFont_, slide.text, words_.width(), kMaxLines);
        return title + kWordsSpacing + text <= words_.height();
    });
}

QRect IntroductionOverlay::artRect() const
{
    const qreal reach = artSide_ * Intro::kArtReach;
    return QRectF(artCenter_.x() - reach, artCenter_.y() - reach, 2 * reach, 2 * reach).toAlignedRect();
}

QRectF IntroductionOverlay::dotRect(int index) const
{
    const auto dotWidth = [this](int i) { return kDot + (kDash - kDot) * std::max(0.0, 1 - std::abs(i - position_)); };
    qreal x = dots_.x();
    for (int i = 0; i < index; ++i)
        x += dotWidth(i) + kDotGap;
    return { x, dots_.y() - kDot / 2, dotWidth(index), kDot };
}

void IntroductionOverlay::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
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

    Intro::ArtContext art;
    art.device = Intro::Device::Computer;
    // The dark scheme's in either: the background is dark.
    art.accent = Theme::palette(Theme::Mode::Dark).accent;
    art.sourceIcons = sourceIcons_();
    art.icon = artIcon;
    const Qt::Alignment align = wide_ ? Qt::AlignLeft : Qt::AlignHCenter;
    for (int i = 0; i < slides_.size(); ++i) {
        // Off the middle, -1 .. 1: the picture lags behind the words.
        const qreal offset = i - position_;
        if (std::abs(offset) >= 1)
            continue;
        const Intro::Slide& slide = slides_[i];

        painter.save();
        painter.setOpacity(std::max(0.0, 1 - std::abs(offset) * 1.4));
        painter.translate(artCenter_ + QPointF(offset * width() * 1.35, 0));
        const qreal scale = 1 - std::abs(offset) * 0.15;
        painter.scale(scale, scale);
        Intro::paintArt(painter, slide.art, artSide_, time_, art);
        painter.restore();

        painter.save();
        painter.setOpacity(std::max(0.0, 1 - std::abs(offset) * 1.5));
        painter.translate(offset * width(), 0);
        const int titleHeight = TextLayout::wrappedHeight(titleFont_, slide.title, words_.width(), kMaxLines);
        const int textHeight = TextLayout::wrappedHeight(textFont_, slide.text, words_.width(), kMaxLines);
        const int block = titleHeight + kWordsSpacing + textHeight;
        // Beside the picture, level with its middle, as far as the dots let them.
        const int lowest = std::max(words_.top(), words_.bottom() + 1 - block);
        const int top = wide_ ? std::clamp(qRound(artCenter_.y() - block / 2.0), words_.top(), lowest) : words_.top();
        const QRect titleRect(words_.left(), top, words_.width(), titleHeight);
        const QRect textRect(words_.left(), top + titleHeight + kWordsSpacing, words_.width(), textHeight);
        for (const bool shadow : { true, false }) {
            painter.setPen(shadow ? QColor(0, 0, 0, 90) : QColor(Qt::white));
            const QPoint shift(0, shadow ? 1 : 0);
            TextLayout::drawWrapped(painter, titleFont_, titleRect.translated(shift), align, slide.title, kMaxLines);
            if (!shadow)
                painter.setPen(QColor(255, 255, 255, 230));
            TextLayout::drawWrapped(painter, textFont_, textRect.translated(shift), align, slide.text, kMaxLines);
        }
        painter.restore();
    }

    painter.setPen(Qt::NoPen);
    for (int i = 0; i < slides_.size(); ++i) {
        const qreal shown = std::max(0.0, 1 - std::abs(i - position_));
        painter.setBrush(QColor::fromRgbF(1, 1, 1, 0.45 + 0.55 * shown));
        painter.drawRoundedRect(dotRect(i), kDot / 2, kDot / 2);
    }
}

void IntroductionOverlay::resizeEvent(QResizeEvent* event)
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

void IntroductionOverlay::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    // The buttons' sizes come from the stylesheet, polished only by now.
    relayout();
    syncTicker();
}

void IntroductionOverlay::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    syncTicker();
}

// Nothing under the slides is reached through them.
void IntroductionOverlay::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton)
        return;
    for (int i = 0; i < slides_.size(); ++i) {
        if (dotRect(i).adjusted(-kDotGap / 2, -kDot, kDotGap / 2, kDot).contains(event->position())) {
            introduction_.goTo(i);
            return;
        }
    }
}
void IntroductionOverlay::mouseReleaseEvent(QMouseEvent*) { }
void IntroductionOverlay::mouseDoubleClickEvent(QMouseEvent* event) { mousePressEvent(event); }
void IntroductionOverlay::wheelEvent(QWheelEvent* event) { event->accept(); }

bool IntroductionOverlay::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == parentWidget()) {
        if (event->type() == QEvent::ActivationChange)
            syncTicker();
        return false;
    }
    // The buttons': one of them always has the focus. The override comes
    // first, for a key that's also a shortcut (a hotkey of the user's, the
    // sheet's Escape) to come here as a key instead.
    if (event->type() == QEvent::ShortcutOverride && handleKey(static_cast<QKeyEvent*>(event), /*act=*/false)) {
        event->accept();
        return true;
    }
    if (event->type() == QEvent::KeyPress && handleKey(static_cast<QKeyEvent*>(event), /*act=*/true))
        return true;
    return QWidget::eventFilter(watched, event);
}

bool IntroductionOverlay::handleKey(QKeyEvent* event, bool act)
{
    if (event->modifiers() & ~Qt::KeypadModifier)
        return false;
    switch (event->key()) {
        case Qt::Key_Left:
            if (act)
                introduction_.previous();
            return true;
        case Qt::Key_Right:
            if (act)
                introduction_.next();
            return true;
        case Qt::Key_Escape:
            if (act)
                introduction_.close();
            return true;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            // Held down, it isn't to run through them all.
            if (act && !event->isAutoRepeat())
                (skip_->hasFocus() ? skip_ : next_)->click();
            return true;
        case Qt::Key_Space:
            // The button's own, but not a shortcut's.
            return !act;
        default:
            return false;
    }
}

bool IntroductionOverlay::focusNextPrevChild(bool next)
{
    // Between the two buttons, and nowhere under the slides.
    (next_->hasFocus() ? skip_ : next_)->setFocus(next ? Qt::TabFocusReason : Qt::BacktabFocusReason);
    return true;
}

} // namespace Ui
