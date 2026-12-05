#pragma once

#include <QObject>
#include <QTimer>

class QWidget;

namespace Ui {

// The quit key held down before the app quits. macOS's Cmd+Q is taken
// over by Integration::QuitKeyMac so that a stray tap doesn't stop the
// music: only a hold (about a second) quits, with a small hint saying so
// while it counts. The class itself is platform-independent — whatever
// pulls the quit key away from the platform feeds it pressed()/
// released(); where nothing does (every other desktop), it never runs.
//
// The hint is not a toast: the main window may be hidden in the tray when
// the key is held, so the hint is its own little frameless window on the
// active screen, not something attached to that window.
class HoldToQuit : public QObject {
    Q_OBJECT

public:
    explicit HoldToQuit(QObject* parent = nullptr);

    // The quit key went down, came up, or stopped mattering (the app lost
    // focus, say). A repeat while already holding doesn't restart the
    // clock; letting go before the hold is up quits nothing, and the full
    // hold emits quitRequested exactly once.
    void pressed();
    void released();
    // For when the key-up will never arrive: the app deactivated while
    // the key was down.
    void cancel();

signals:
    void quitRequested();

private:
    // The concrete hint window type lives entirely in the .cpp, same as
    // ThemedToolTip's popup — an implementation detail, not part of the
    // public API. Lazily created, never parented (a top-level window,
    // cleaned up by QApplication at exit).
    QWidget* hint_ = nullptr;
    QTimer holdTimer_;
    bool holding_ = false;
};

} // namespace Ui
