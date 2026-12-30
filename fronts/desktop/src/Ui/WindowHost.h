#pragma once

#include <QObject>
#include <QString>

#include <memory>

class QEvent;

namespace App {
class DesktopCore;
}

namespace Ui {

class MainWindow;

// Owns the main window, and can replace it with a new one — e.g. to switch
// the glass background, which is fixed when a window is created. Nothing
// is lost doing that: all the state lives in App::Core, and a new window
// shows it as it is at once (see fronts/desktop/AGENTS.md). Everything that has
// to reach "the window" — the tray, MPRIS, notifications, main() — goes
// through here rather than holding on to one.
class WindowHost : public QObject {
    Q_OBJECT

public:
    explicit WindowHost(App::DesktopCore& core, QObject* parent = nullptr);
    ~WindowHost() override;

    MainWindow* window() const { return window_.get(); }

    void show();
    // See MainWindow's own.
    bool isOnScreen() const;
    void toggleShown();
    void bringToFront(const QString& activationToken = QString());
    // Quit for real — backends shut down first (aboutToReallyQuit()).
    void quit();

    // Replaces the window with a new one in the same place and state (shown
    // or not) — once control is back in the event loop, so it's safe to
    // ask for from inside the window itself.
    void recreate();

signals:
    void aboutToReallyQuit();
    // See MainWindow's own.
    void checkForUpdatesRequested();
    void updateRequested();
    // A new window is up (the first one included).
    void windowCreated(Ui::MainWindow* window);

protected:
    // The application object's Quit events — the platform asking for
    // termination; see the .cpp for what becomes of them.
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void create();

    App::DesktopCore& core_;
    std::unique_ptr<MainWindow> window_;
    bool recreatePending_ = false;
    // A graceful quit has been started (the window announced it, whatever
    // asked for it): the next Quit event is main()'s own final exit, not a
    // new request to convert.
    bool quitting_ = false;
};

} // namespace Ui
