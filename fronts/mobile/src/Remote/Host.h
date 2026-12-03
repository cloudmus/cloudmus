#pragma once

#include <QObject>
#include <QRemoteObjectHost>

namespace App {
class MobileCore;
}

namespace Remote {

// Offers the core's view models to views in another process (the Android UI
// process; `--split` on the desktop) over a local socket at `socketPath`.
class Host : public QObject {
    Q_OBJECT

public:
    Host(App::MobileCore& core, const QString& socketPath, QObject* parent = nullptr);

    bool listening() const { return listening_; }

private:
    // While the view is hidden, NowPlaying isn't offered: only what it is on
    // return matters, and its changes (the position four times a second)
    // would pile up unread. The replica waits, and gets the latest of each.
    void setPaused(bool paused);

    App::MobileCore& core_;
    bool paused_ = false;
    QRemoteObjectHost host_;
    bool listening_ = false;
};

} // namespace Remote
