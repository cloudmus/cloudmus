#include "WindowHost.h"

#include <QCoreApplication>
#include <QEvent>
#include <QTimer>

#include "DesktopCore.h"
#include "MainWindow.h"
#include "Tokens.h"

namespace Ui {

WindowHost::WindowHost(App::DesktopCore& core, QObject* parent)
    : QObject(parent)
    , core_(core)
{
    create();
    // The platform asks the app to terminate as a QEvent::Quit on the
    // application object (macOS's Dock Quit or a log-out; also Qt's own
    // final qApp->quit(), once the backends are down) — eventFilter()
    // turns the first into a graceful quit.
    qApp->installEventFilter(this);
    // Glass is set up as a window is created — switching it takes a new one.
    connect(&Theme::notifier(), &Theme::Notifier::glassChanged, this, &WindowHost::recreate);
    // ...and so are its texts, built as the widgets are: a new window, in the
    // new language, rather than every label told to read its text again.
    connect(&core_.translator(), &I18n::Translator::languageChanged, this, &WindowHost::recreate);
}

WindowHost::~WindowHost() = default;

void WindowHost::create()
{
    window_ = std::make_unique<MainWindow>(core_);
    connect(window_.get(), &MainWindow::aboutToReallyQuit, this, [this]() {
        // The window also quits on its own (its Quit item, its close button
        // when that doesn't go to the tray), not only through quit().
        quitting_ = true;
        emit aboutToReallyQuit();
    });
    connect(window_.get(), &MainWindow::checkForUpdatesRequested, this, &WindowHost::checkForUpdatesRequested);
    connect(window_.get(), &MainWindow::updateRequested, this, &WindowHost::updateRequested);
    emit windowCreated(window_.get());
}

void WindowHost::show() { window_->show(); }

bool WindowHost::isOnScreen() const { return window_->isOnScreen(); }

void WindowHost::toggleShown() { window_->toggleShown(); }

void WindowHost::bringToFront(const QString& activationToken) { window_->bringToFront(activationToken); }

void WindowHost::quit() { window_->quitForReal(); }

bool WindowHost::eventFilter(QObject* watched, QEvent* event)
{
    // A termination the app didn't start itself arrives as QEvent::Quit
    // on the application object (on macOS: [NSApp terminate:] — the
    // Dock's Quit item, a log-out; on any platform: qApp->quit()).
    // Left alone, the event exits the event loop at once. One the app
    // isn't already quitting through is turned into the same graceful
    // quit as the Quit menu item — the window closes, aboutToReallyQuit()
    // runs, backends shut down, and only then does main() end the app;
    // ignoring the event vetoes the termination at the platform level
    // (NSApp stays alive until then). Once that quit is under way, the
    // next Quit event — main()'s own final qApp->quit() — goes through:
    // the default handling, exiting, is exactly what's wanted then, and
    // catching it again would never let the app end.
    if (watched == qApp && event->type() == QEvent::Quit && !quitting_) {
        event->ignore();
        quit();
        return true; // consumed: Qt's own Quit handling must not exit the loop yet
    }
    return QObject::eventFilter(watched, event);
}

void WindowHost::recreate()
{
    if (recreatePending_)
        return;
    recreatePending_ = true;
    QTimer::singleShot(0, this, [this]() {
        recreatePending_ = false;
        const bool visible = window_->isVisible();
        // The old window saves its geometry as it goes; the new one picks
        // it up, maximized or not.
        window_.reset();
        create();
        if (visible)
            window_->show();
    });
}

} // namespace Ui
