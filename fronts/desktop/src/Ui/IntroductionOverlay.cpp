#include "IntroductionOverlay.h"

#include <QKeyEvent>
#include <QPainter>
#include <QPushButton>
#include <QStyle>

#include <algorithm>

#include "AnimatedPresenter.h"
#include "Art.h"
#include "Icons.h"
#include "Introduction.h"
#include "SlideDeck.h"
#include "Spacing.h"
#include "Tokens.h"
#include "Typography.h"

namespace Ui {

namespace {

const TransitionEffect kEnter { 250, QEasingCurve::OutCubic, { 0.0, 1.0 } };
const TransitionEffect kExit { 250, QEasingCurve::InCubic, { 0.0, 1.04 } };

constexpr int kMargin = Theme::Spacing::space6;
constexpr int kMaxButtonWidth = 320;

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
{
    // Here, with every member made: it hides this widget, and hideEvent() uses them.
    presenter_ = new AnimatedPresenter(this, kEnter, kExit);
    setObjectName(QStringLiteral("introduction"));
    setGeometry(window->rect());
    setAttribute(Qt::WA_OpaquePaintEvent);

    deck_ = new SlideDeck(this);
    deck_->setMargin(kMargin);
    QList<SlideDeck::Slide> slides;
    for (const Intro::Slide& slide : slides_)
        slides.append({ slide.seed, slide.title, slide.text });
    deck_->setSlides(slides);
    deck_->setArtPainter([this](QPainter& painter, int slide, qreal side, qint64 ms) {
        Intro::ArtContext art;
        art.device = Intro::Device::Computer;
        // The dark scheme's in either: the background is dark.
        art.accent = Theme::palette(Theme::Mode::Dark).accent;
        art.sourceIcons = sourceIcons_();
        art.icon = artIcon;
        Intro::paintArt(painter, slides_[slide].art, side, ms, art);
    });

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

    connect(&introduction_, &App::Introduction::currentChanged, this,
        [this]() { deck_->goTo(introduction_.current(), isVisible()); });
    // A dot clicked on the deck.
    connect(deck_, &SlideDeck::currentChanged, this, [this]() {
        introduction_.goTo(deck_->current());
        showCurrent();
    });
    connect(&introduction_, &App::Introduction::openChanged, this, [this]() { syncOpen(/*animate=*/true); });
    connect(presenter_, &AnimatedPresenter::presented, this, [this]() { next_->setFocus(); });
    connect(presenter_, &AnimatedPresenter::dismissed, this, &IntroductionOverlay::dismissed);
    showCurrent();
    // A new window with them up already: at the launch, or in place of another.
    syncOpen(/*animate=*/false);
}

bool IntroductionOverlay::isPresented() const { return presenter_->isPresented(); }

bool IntroductionOverlay::isMoving() const { return deck_->isMoving(); }

bool IntroductionOverlay::wordsFit() const { return deck_->wordsFit(); }

void IntroductionOverlay::syncOpen(bool animate)
{
    if (!introduction_.isOpen()) {
        presenter_->dismiss();
        // Back to what the window's own layout needs.
        parentWidget()->setMinimumSize(0, 0);
        return;
    }
    // Before they're presented, at the size the window has then.
    parentWidget()->setMinimumSize(SlideDeck::minimumDeckSize().expandedTo(parentWidget()->minimumSizeHint()));
    setGeometry(parentWidget()->rect());
    deck_->goTo(introduction_.current(), /*animate=*/false);
    showCurrent();
    deck_->prepare();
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

void IntroductionOverlay::showCurrent()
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
}

void IntroductionOverlay::relayout()
{
    const int w = width();
    const int h = height();
    deck_->setGeometry(rect());

    const QSize skipSize = skip_->sizeHint();
    skip_->setGeometry(QRect(QPoint(w - skipSize.width() - Theme::Spacing::space4, Theme::Spacing::space4), skipSize));
    const int buttonHeight = next_->sizeHint().height();
    deck_->setInsets(skip_->geometry().bottom() + Theme::Spacing::space2, kMargin + buttonHeight);

    // Under the words' column.
    const QRect column = deck_->column();
    const int buttonWidth = std::min(column.width(), kMaxButtonWidth);
    next_->setGeometry(
        deck_->isWide() ? column.x() : (w - buttonWidth) / 2, h - kMargin - buttonHeight, buttonWidth, buttonHeight);
}

void IntroductionOverlay::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    relayout();
}

void IntroductionOverlay::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    // The buttons' sizes come from the stylesheet, polished only by now.
    relayout();
}

bool IntroductionOverlay::eventFilter(QObject* watched, QEvent* event)
{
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
    if (deck_->handleKey(event, act))
        return true;
    if (event->modifiers() & ~Qt::KeypadModifier)
        return false;
    switch (event->key()) {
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
