#include "UpdateFlow.h"

#include <QEvent>
#include <QTimer>

#include <utility>

#include "Analytics.h"
#include "HighlightsScreen.h"
#include "InfoDialog.h"
#include "MainWindow.h"
#include "UpdateDialog.h"
#include "UpdateScreen.h"
#include "WhatsNewDialog.h"
#include "WindowHost.h"

namespace Ui {

namespace {
constexpr int kStartupCheckDelayMs = 5000;
} // namespace

UpdateFlow::UpdateFlow(ViewModel::UpdateScreen& screen, ViewModel::HighlightsScreen& highlights, WindowHost& windowHost,
    App::Analytics& analytics, QObject* parent)
    : QObject(parent)
    , screen_(screen)
    , highlights_(highlights)
    , windowHost_(windowHost)
    , analytics_(analytics)
{
    connect(&windowHost_, &WindowHost::checkForUpdatesRequested, this, [this]() {
        // One is open already, maybe mid-download: that's the answer.
        if (dialog_) {
            dialog_->raise();
            dialog_->activateWindow();
            return;
        }
        screen_.check();
    });
    connect(&windowHost_, &WindowHost::updateRequested, this, [this]() {
        screen_.reopen();
        if (dialog_ || screen_.step() != ViewModel::UpdateScreen::Offer)
            return;
        offerPage_ = 0;
        manualOffer_ = true;
        request(Kind::Offer);
    });
    connect(&screen_, &ViewModel::UpdateScreen::offered, this, &UpdateFlow::offer);
    connect(&screen_, &ViewModel::UpdateScreen::checkingChanged, this, [this]() {
        // The About dialog tells it itself.
        if (screen_.checking() || screen_.checkHeading().isEmpty() || windowHost_.window()->aboutShown())
            return;
        // Rich text (InfoDialog's label detects it): the versions in bold.
        const QString heading = screen_.checkHeading();
        const QString text = screen_.checkText();
        screen_.clearCheck();
        InfoDialog(tr("Updates"), heading, text, QString(), windowHost_.window()).exec();
    });
    connect(&screen_, &ViewModel::UpdateScreen::stepTaken, this,
        [this](const QString& step) { analytics_.recordUpdate(step); });
    connect(&highlights_, &ViewModel::HighlightsScreen::openChanged, this, &UpdateFlow::whatsNewOpened);
    connect(&windowHost_, &WindowHost::windowCreated, this, [this]() {
        watchWindow();
        // What was up went with the old window: up again in the new one, at
        // the page it was.
        if (highlights_.open())
            request(Kind::WhatsNew);
        if (screen_.step() == ViewModel::UpdateScreen::Offer)
            request(Kind::Offer);
    });
    watchWindow();
}

void UpdateFlow::checkAtStartup()
{
    QTimer::singleShot(kStartupCheckDelayMs, this, [this]() { screen_.checkAutomatically(); });
}

void UpdateFlow::showWhatsNewAfterUpdate(bool newInstall)
{
    afterUpdateNewInstall_ = newInstall;
    startAfterUpdate();
}

void UpdateFlow::startAfterUpdate()
{
    if (!afterUpdateNewInstall_ || !windowHost_.window()->isVisible())
        return;
    const bool newInstall = *std::exchange(afterUpdateNewInstall_, std::nullopt);
    highlights_.showAfterUpdate(newInstall);
}

bool UpdateFlow::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Show && watched == windowHost_.window()
        && (!waiting_.isEmpty() || afterUpdateNewInstall_)) {
        // After the window is up, not in the middle of its showing.
        QTimer::singleShot(0, this, [this]() {
            startAfterUpdate();
            showWaiting();
        });
    }
    return QObject::eventFilter(watched, event);
}

void UpdateFlow::offer(bool manual)
{
    if (dialog_)
        return;
    analytics_.recordUpdate(QStringLiteral("offered"), manual);
    offerPage_ = 0;
    manualOffer_ = manual;
    // Asked for in the About dialog: this is the answer, in its place.
    if (manual)
        windowHost_.window()->closeAbout();
    request(Kind::Offer);
}

void UpdateFlow::whatsNewOpened()
{
    if (!highlights_.open()) {
        waiting_.removeAll(Kind::WhatsNew);
        if (whatsNew_)
            whatsNew_->deleteLater();
        return;
    }
    whatsNewPage_ = 0;
    // An update's dialog that's up has its turn first: brought forward, so
    // that asking for this isn't met with nothing.
    if (dialog_) {
        dialog_->raise();
        dialog_->activateWindow();
    }
    request(Kind::WhatsNew);
}

void UpdateFlow::request(Kind kind)
{
    if (!waiting_.contains(kind))
        waiting_.append(kind);
    showWaiting();
}

void UpdateFlow::showWaiting()
{
    // One at a time, each at the window's leisure: not popping up over the
    // desktop from the tray, unless it was asked for.
    if (dialog_ || whatsNew_ || waiting_.isEmpty())
        return;
    const Kind kind = waiting_.first();
    if (!windowHost_.window()->isVisible() && !(kind == Kind::Offer && manualOffer_))
        return;
    waiting_.removeFirst();
    if (kind == Kind::Offer && screen_.step() == ViewModel::UpdateScreen::Offer)
        showOffer();
    else if (kind == Kind::WhatsNew && highlights_.open())
        showWhatsNew();
    // What came to nothing leaves the way to the next.
    showWaiting();
}

void UpdateFlow::showOffer()
{
    dialog_ = new UpdateDialog(screen_, windowHost_.window());
    connect(dialog_, &UpdateDialog::quitRequested, &windowHost_, &WindowHost::quit, Qt::QueuedConnection);
    connect(dialog_, &UpdateDialog::pageChanged, this, [this](int page) { offerPage_ = page; });
    connect(dialog_, &QObject::destroyed, this, [this]() { QTimer::singleShot(0, this, &UpdateFlow::showWaiting); });
    dialog_->setPage(offerPage_);
    dialog_->show();
}

void UpdateFlow::showWhatsNew()
{
    whatsNew_ = new WhatsNewDialog(highlights_, windowHost_.window());
    connect(whatsNew_, &WhatsNewDialog::pageChanged, this, [this](int page) { whatsNewPage_ = page; });
    connect(whatsNew_, &QObject::destroyed, this, [this]() { QTimer::singleShot(0, this, &UpdateFlow::showWaiting); });
    whatsNew_->setPage(whatsNewPage_);
    whatsNew_->show();
}

void UpdateFlow::watchWindow() { windowHost_.window()->installEventFilter(this); }

} // namespace Ui
