#include "UpdateDialog.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFrame>
#include <QLabel>
#include <QLocale>
#include <QLoggingCategory>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

#include "DialogButtons.h"
#include "Installer.h"
#include "LottieSlideDeck.h"
#include "Radius.h"
#include "ReleaseNotesView.h"
#include "Spacing.h"
#include "Tokens.h"
#include "Typography.h"
#include "UpdateScreen.h"

namespace Ui {

namespace {

Q_LOGGING_CATEGORY(lcUpdate, "cloudmus.update")

} // namespace

UpdateDialog::UpdateDialog(ViewModel::UpdateScreen& screen, QWidget* parent)
    : QDialog(parent)
    , screen_(screen)
{
    setWindowTitle(tr("CloudMus Update"));
    setProperty("themed", true); // see StyleSheet.cpp's dialogsBlock() for why
    setProperty("themedControls", true);
    // Modal while it asks something (see setStep()); not during the long
    // download, when the player should stay usable.
    setAttribute(Qt::WA_DeleteOnClose);

    heading_ = new QLabel(this);
    heading_->setFont(Theme::font(Theme::TextStyle::Display));
    // No word wrap on the two labels: a wrapped QLabel's height depends on
    // its width, which QLayout can't turn into a window minimum — the
    // lines would overlap in a narrow window. Unwrapped, they set the
    // window's minimum width instead, and anything long (a reason, an
    // error) goes in the scrolling box below.
    heading_->setWordWrap(false);

    text_ = new QLabel(this);
    text_->setFont(Theme::font(Theme::TextStyle::Body));
    text_->setWordWrap(false);
    text_->setTextFormat(Qt::RichText); // the versions are in bold

    notes_ = new ReleaseNotesView(this);

    deck_ = new LottieSlideDeck(this);
    deck_->setNavigationButtons(true);
    deck_->setMargin(Theme::Spacing::space5);
    deck_->setCornerRadius(Theme::Radius::md);
    deck_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    deck_->hide();
    connect(deck_, &SlideDeck::lastPageReached, &screen_, &ViewModel::UpdateScreen::slidesSeen);
    connect(deck_, &SlideDeck::currentChanged, this, [this]() { emit pageChanged(deck_->current()); });

    progressBar_ = new QProgressBar(this);
    progressBar_->setProperty("themed", true); // see StyleSheet.cpp's progressBarBlock()
    progressBar_->setTextVisible(false);
    progressBar_->setMaximumHeight(6); // a thin bar; it has no natural height of its own
    progressLabel_ = new QLabel(this);
    progressLabel_->setObjectName(QStringLiteral("secondaryLabel")); // colors: see StyleSheet.cpp's panelsBlock()
    progressLabel_->setFont(Theme::font(Theme::TextStyle::BodySecondary));

    buttons_ = new QDialogButtonBox(this);

    auto* root = new QVBoxLayout(this);
    root_ = root;
    root->setContentsMargins(
        Theme::Spacing::space6, Theme::Spacing::space6, Theme::Spacing::space6, Theme::Spacing::space5);
    root->setSpacing(Theme::Spacing::space3);
    // The window's size limits follow the layout's. Everything but the
    // changes box has a fixed height (Maximum vertically: grows no further than its
    // hint), so without the box — the download — the window can't be
    // stretched vertically.
    root->setSizeConstraint(QLayout::SetMinAndMaxSize);
    for (QWidget* widget : { static_cast<QWidget*>(heading_), static_cast<QWidget*>(text_),
             static_cast<QWidget*>(progressBar_), static_cast<QWidget*>(progressLabel_) })
        widget->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    root->addWidget(heading_);
    root->addWidget(text_);
    root->addWidget(deck_, 1); // with slides, the extra height goes here
    root->addWidget(notes_, 1); // else here
    root->addWidget(progressBar_);
    root->addWidget(progressLabel_);
    root->addSpacing(Theme::Spacing::space3);
    root->addWidget(buttons_);

    connect(&screen_, &ViewModel::UpdateScreen::stepChanged, this, &UpdateDialog::showStep);
    connect(&screen_, &ViewModel::UpdateScreen::progressChanged, this, &UpdateDialog::showProgress);
    connect(&screen_, &ViewModel::UpdateScreen::slidesChanged, this, &UpdateDialog::syncSlides);
    showStep();
}

int UpdateDialog::page() const { return notesInDeck_ ? deck_->current() : 0; }

void UpdateDialog::setPage(int page)
{
    if (notesInDeck_)
        deck_->goTo(page, /*animate=*/false);
}

void UpdateDialog::reject()
{
    screen_.close();
    QDialog::reject();
}

void UpdateDialog::showStep()
{
    const int step = screen_.step();
    if (step == shownStep_ && step != ViewModel::UpdateScreen::Failed)
        return;
    shownStep_ = step;
    switch (step) {
        case ViewModel::UpdateScreen::Offer:
            showOffer();
            break;
        case ViewModel::UpdateScreen::Downloading:
            showDownload();
            break;
        case ViewModel::UpdateScreen::Ready:
            // No second question: Install was already the answer.
            install();
            break;
        case ViewModel::UpdateScreen::Failed:
            showFailure(screen_.error());
            break;
        default:
            break;
    }
}

void UpdateDialog::showOffer()
{
    const Update::PendingUpdate& update = *screen_.pendingUpdate();
    const QString reason = screen_.unavailableReason();
    setStep(Step::Offer, tr("A new version of CloudMus is available"),
        tr("Version <b>%1</b> is out — you have <b>%2</b>.")
            .arg(screen_.version().toHtmlEscaped(), screen_.currentVersionText().toHtmlEscaped()));
    QStringList versionLines;
    for (const Update::Release& release : update.releases)
        versionLines.append(release.name);
    notes_->setNotes(screen_.notes(), versionLines, reason);

    QPushButton* skip = addButton(tr("Skip This Version"), "secondary");
    connect(skip, &QPushButton::clicked, this, [this]() {
        screen_.skip();
        QDialog::reject();
    });
    if (screen_.via() == ViewModel::UpdateScreen::Here) {
        QPushButton* install = addButton(tr("Install"), "primary");
        connect(install, &QPushButton::clicked, &screen_, &ViewModel::UpdateScreen::install);
        install->setDefault(true);
    } else {
        QPushButton* open = addButton(tr("Open Release Page"), "primary");
        connect(open, &QPushButton::clicked, this, &UpdateDialog::openReleasePage);
        open->setDefault(true);
    }
}

void UpdateDialog::showDownload()
{
    setStep(Step::Downloading, tr("Downloading CloudMus %1").arg(screen_.version()), QString());
    QPushButton* cancel = addButton(tr("Cancel"), "secondary");
    connect(cancel, &QPushButton::clicked, this, &UpdateDialog::reject);
    showProgress();
}

void UpdateDialog::showProgress()
{
    const double progress = screen_.progress();
    if (progress < 0) {
        progressBar_->setRange(0, 0); // until the size is known
    } else {
        progressBar_->setRange(0, 1000);
        progressBar_->setValue(int(progress * 1000));
    }
    progressLabel_->setText(screen_.progressText());
}

void UpdateDialog::showFailure(const QString& error)
{
    setStep(Step::Failed, tr("The update didn't work out"), QString());
    notes_->setPlainText(tr("%1\n\nYou can try again later or download the new version yourself.").arg(error));
    QPushButton* open = addButton(tr("Open Release Page"), "secondary");
    connect(open, &QPushButton::clicked, this, &UpdateDialog::openReleasePage);
    QPushButton* close = addButton(tr("Close"), "primary");
    connect(close, &QPushButton::clicked, this, &UpdateDialog::reject);
    close->setDefault(true);
}

void UpdateDialog::install()
{
    // Putting it in place can take a few seconds (on macOS the app is
    // copied out of the DMG).
    setStep(Step::Downloading, tr("Installing CloudMus %1").arg(screen_.version()), QString());
    progressBar_->setRange(0, 0);
    progressLabel_->clear();
    QString error;
    const QString path = screen_.downloadedFile();
    qCDebug(lcUpdate).noquote() << "installing" << screen_.version() << "from" << path;
    if (!Update::Installer::launch(path, screen_.pendingUpdate()->latest(), &error)) {
        screen_.installFailed(error);
        return;
    }
    screen_.installStarted();
    emit quitRequested();
    accept();
}

void UpdateDialog::openReleasePage()
{
    // The dialog stays open: the desktop's portal opens the page for this
    // window asynchronously, and closing (deleting) it right away can
    // cancel the request before the browser has been asked.
    screen_.releasePageOpened();
    const QUrl url(screen_.releasePage());
    if (!QDesktopServices::openUrl(url)) {
        qWarning() << "Update: couldn't open" << url;
        showFailure(tr("Couldn't open %1 in a browser").arg(url.toString()));
    }
}

void UpdateDialog::setStep(Step step, const QString& heading, const QString& text)
{
    const Qt::WindowModality modality = step == Step::Downloading ? Qt::NonModal : Qt::ApplicationModal;
    if (modality != windowModality()) {
        // A shown window takes a new modality only when shown again.
        const bool shown = isVisible();
        if (shown)
            hide();
        setWindowModality(modality);
        if (shown)
            show();
    }
    heading_->setText(heading);
    text_->setText(text);
    text_->setVisible(!text.isEmpty());
    step_ = step;
    syncSlides();
    progressBar_->setVisible(step == Step::Downloading);
    progressLabel_->setVisible(step == Step::Downloading);
    // Not clear(), which deletes them at once: this may run from one's
    // own click.
    for (QAbstractButton* button : buttons_->buttons()) {
        buttons_->removeButton(button);
        button->hide();
        button->deleteLater();
    }
    layout()->activate();
    adjustSize(); // to the layout's hint
}

void UpdateDialog::syncSlides()
{
    const bool slides = step_ == Step::Offer && !screen_.slides().isEmpty();
    if (slides)
        deck_->setLottieSlides(screen_.slides());
    showNotesInDeck(slides);
    const bool changed = deck_->isVisibleTo(this) != slides;
    deck_->setVisible(slides);
    if (!slides)
        notes_->setVisible(step_ == Step::Offer || step_ == Step::Failed);
    if (changed && isVisible()) {
        layout()->activate();
        adjustSize();
    }
}

void UpdateDialog::showNotesInDeck(bool inDeck)
{
    if (inDeck == notesInDeck_)
        return;
    notesInDeck_ = inDeck;
    if (inDeck) {
        root_->removeWidget(notes_);
        deck_->setLastPage(notes_);
    } else {
        deck_->setLastPage(nullptr);
        root_->insertWidget(root_->indexOf(deck_) + 1, notes_, 1);
    }
}

QPushButton* UpdateDialog::addButton(const QString& text, const char* variant)
{
    // ActionRole for all: their order is the order added, not the
    // platform's idea of where a Cancel or an OK goes.
    QPushButton* button = buttons_->addButton(text, QDialogButtonBox::ActionRole);
    styleDialogButton(button, variant);
    deck_->watchKeys(button);
    return button;
}

} // namespace Ui
