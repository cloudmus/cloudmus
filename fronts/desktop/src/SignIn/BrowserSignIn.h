#pragma once

#include <QHash>
#include <QObject>
#include <QString>

#include <functional>
#include <memory>

#include "Engine.h"

namespace Config {
class Settings;
}

namespace Rpc {
class AuthStates;
class SourceManager;
}

namespace ViewModel {
class SourcePage;
}

namespace SignIn {

class Session;

// The sources' `browser` sign-ins: whether this machine can carry one out,
// and the window of each that's under way (one a source). What comes of it
// goes to the source. Part of App::DesktopCore, as both the source's page and
// its Settings page start one.
class BrowserSignIn : public QObject {
    Q_OBJECT

public:
    BrowserSignIn(Config::Settings& settings, Rpc::AuthStates& authStates, Rpc::SourceManager& sourceManager,
        ViewModel::SourcePage& sourcePage, QObject* parent = nullptr);
    ~BrowserSignIn() override;

    // The platform's browser: without one, nothing is available. The factory
    // may return null when it's gone after all.
    struct Browser {
        std::function<std::unique_ptr<Engine>()> make;
        bool takesProxy = true;
    };
    void setBrowser(Browser browser);
    // There's no browser here until the user installs one, with `command` if
    // it's known.
    void setInstallable(const QString& command);

    // What a source's sign-in card offers.
    struct Offer {
        bool available = false; // as isAvailable()
        bool open = false;
        bool installable = false; // the browser could be, see setInstallable()
        QString installCommand;
    };
    Offer offer(const QString& sourceId) const;

    // The source asks for a sign-in that can be carried out here.
    bool isAvailable(const QString& sourceId) const;
    bool isOpen(const QString& sourceId) const { return sessions_.contains(sourceId); }

    // Opens the window, or brings the one there is to the front.
    void start(const QString& sourceId);
    void cancel(const QString& sourceId);

signals:
    void availableChanged();
    void openChanged(const QString& sourceId, bool open);
    void failed(const QString& sourceId, const QString& error);

private:
    void drop(const QString& sourceId);

    Config::Settings& settings_;
    Rpc::AuthStates& authStates_;
    Rpc::SourceManager& sourceManager_;
    ViewModel::SourcePage& sourcePage_;
    Browser browser_;
    bool installable_ = false;
    QString installCommand_;
    QHash<QString, Session*> sessions_;
};

} // namespace SignIn
