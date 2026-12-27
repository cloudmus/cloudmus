#include "WhatsNewDialog.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStackedLayout>
#include <QVBoxLayout>

#include "CircularLoader.h"
#include "Debounce.h"
#include "DialogButtons.h"
#include "HighlightsScreen.h"
#include "Radius.h"
#include "ReleaseNotesView.h"
#include "ReleaseSlideDeck.h"
#include "Spacing.h"
#include "Tokens.h"
#include "Typography.h"

namespace Ui {

namespace {
// A round loader has no natural size.
constexpr int kLoaderSize = 2 * Theme::Spacing::space6;
} // namespace

WhatsNewDialog::WhatsNewDialog(ViewModel::HighlightsScreen& screen, QWidget* parent)
    : QDialog(parent)
    , screen_(screen)
{
    setWindowTitle(tr("What's New"));
    setProperty("themed", true); // see StyleSheet.cpp's dialogsBlock() for why
    setAttribute(Qt::WA_DeleteOnClose);

    heading_ = new QLabel(this);
    heading_->setFont(Theme::font(Theme::TextStyle::Display));
    heading_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);

    loader_ = new CircularLoader(this);
    loader_->setFixedSize(kLoaderSize, kLoaderSize);
    loadingPage_ = new QWidget(this);
    auto* loadingLayout = new QVBoxLayout(loadingPage_);
    loadingLayout->addWidget(loader_, 0, Qt::AlignCenter);

    message_ = new QLabel(this);
    message_->setFont(Theme::font(Theme::TextStyle::Body));
    message_->setWordWrap(true);
    message_->setAlignment(Qt::AlignCenter);

    deck_ = new ReleaseSlideDeck(this);
    deck_->setMargin(Theme::Spacing::space5);
    deck_->setCornerRadius(Theme::Radius::md);
    connect(deck_, &SlideDeck::lastPageReached, &screen_, &ViewModel::HighlightsScreen::slidesSeen);
    connect(deck_, &SlideDeck::currentChanged, this, [this]() {
        syncButtons();
        emit pageChanged(deck_->current());
    });

    notes_ = new ReleaseNotesView(this);

    // Not a QDialogButtonBox: its order of buttons is the platform's.
    back_ = new QPushButton(tr("Back"), this);
    back_->setObjectName(QStringLiteral("whatsNewBack"));
    styleDialogButton(back_, "secondary");
    back_->setAutoDefault(false);
    connect(back_, &QPushButton::clicked, deck_, &SlideDeck::previous);
    primary_ = new QPushButton(this);
    primary_->setObjectName(QStringLiteral("whatsNewPrimary"));
    styleDialogButton(primary_, "primary");
    primary_->setDefault(true);
    connect(primary_, &QPushButton::clicked, this, &WhatsNewDialog::primaryClicked);
    deck_->watchKeys(back_);
    deck_->watchKeys(primary_);
    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(Theme::Spacing::space2);
    buttons->addStretch(1);
    buttons->addWidget(back_);
    buttons->addWidget(primary_);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(
        Theme::Spacing::space6, Theme::Spacing::space6, Theme::Spacing::space6, Theme::Spacing::space5);
    root->setSpacing(Theme::Spacing::space3);
    root->addWidget(heading_);
    stack_ = new QStackedLayout;
    stack_->addWidget(loadingPage_);
    stack_->addWidget(message_);
    stack_->addWidget(deck_);
    stack_->addWidget(notes_);
    root->addLayout(stack_, 1);
    root->addSpacing(Theme::Spacing::space3);
    root->addLayout(buttons);

    sync_ = new Timing::Debounce(0, [this]() { sync(); }, this);
    for (auto signal : { &ViewModel::HighlightsScreen::versionChanged, &ViewModel::HighlightsScreen::slidesChanged,
             &ViewModel::HighlightsScreen::notesChanged, &ViewModel::HighlightsScreen::errorChanged,
             &ViewModel::HighlightsScreen::loadingChanged })
        connect(&screen_, signal, sync_, &Timing::Debounce::trigger);
    sync();
}

void WhatsNewDialog::reject()
{
    screen_.close();
    QDialog::reject();
}

int WhatsNewDialog::page() const { return stack_->currentWidget() == deck_ ? deck_->current() : 0; }

void WhatsNewDialog::setPage(int page)
{
    if (stack_->currentWidget() == deck_)
        deck_->goTo(page, /*animate=*/false);
}

void WhatsNewDialog::sync()
{
    const QString version = screen_.version();
    heading_->setText(version.isEmpty() ? tr("What's New") : tr("What's New in CloudMus %1").arg(version));

    const bool loading = screen_.loading();
    loader_->setActive(loading);
    if (loading) {
        stack_->setCurrentWidget(loadingPage_);
    } else if (!screen_.error().isEmpty()) {
        message_->setText(screen_.error());
        stack_->setCurrentWidget(message_);
    } else {
        const QString notes = screen_.notes();
        const bool slides = !screen_.slides().isEmpty();
        if (slides)
            deck_->setReleaseSlides(screen_.slides());
        showNotesInDeck(slides && !notes.isEmpty());
        if (notes != shownNotes_) {
            shownNotes_ = notes;
            notes_->setNotes(notes, ReleaseNotesView::versionLinesOf(notes));
        }
        stack_->setCurrentWidget(slides ? static_cast<QWidget*>(deck_) : static_cast<QWidget*>(notes_));
    }
    syncButtons();
}

void WhatsNewDialog::showNotesInDeck(bool inDeck)
{
    if (inDeck == notesInDeck_)
        return;
    notesInDeck_ = inDeck;
    if (inDeck) {
        stack_->removeWidget(notes_);
        deck_->setLastPage(notes_);
    } else {
        deck_->setLastPage(nullptr);
        stack_->addWidget(notes_);
    }
}

void WhatsNewDialog::syncButtons()
{
    const bool slides = stack_->currentWidget() == deck_;
    back_->setVisible(slides && deck_->current() > 0);
    const bool content = slides || stack_->currentWidget() == notes_;
    primary_->setText(!content ? tr("Close") : slides && !deck_->onLast() ? tr("Next", "introduction") : tr("Done"));
}

void WhatsNewDialog::primaryClicked()
{
    if (stack_->currentWidget() == deck_ && !deck_->onLast())
        deck_->next();
    else
        reject();
}

} // namespace Ui
