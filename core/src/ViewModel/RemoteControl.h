#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QStringList>

#include <functional>

#include "Addresses.h"
#include "Api.h"
#include "HttpServer.h"

namespace App {
class Core;
}

namespace ViewModel {

// The web remote (docs/web-remote.md) as a view sets it up: on or off, and the
// links to open it by, for a QR code and for copying.
//
// Plain types, slots and a notify signal per property: on mobile this is
// reached through a Qt Remote Objects replica.
class RemoteControl : public QObject {
    Q_OBJECT
    // The setting; off by default. running: it is on and listening.
    Q_PROPERTY(bool enabled READ enabled NOTIFY enabledChanged)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    // "http://192.168.1.5:8787/#<key>", one for each address of this device,
    // the likeliest to be reached first; empty while not running or with no
    // network. Which one a guest can open isn't known: the view shows one and
    // offers the next. It keeps to the link it shows while that is in the
    // list, whatever its place in it becomes.
    Q_PROPERTY(QStringList links READ links NOTIFY linksChanged)
    Q_PROPERTY(QString shownLink READ shownLink NOTIFY shownLinkChanged)
    Q_PROPERTY(int shownIndex READ shownIndex NOTIFY shownIndexChanged)
    Q_PROPERTY(int port READ port NOTIFY portChanged)
    // Pages open now.
    Q_PROPERTY(int clients READ clients NOTIFY clientsChanged)
    // Why it isn't running though enabled; empty otherwise.
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)

public:
    static constexpr quint16 kDefaultPort = 8787;

    explicit RemoteControl(App::Core& core, QObject* parent = nullptr);
    ~RemoteControl() override;

    bool enabled() const;
    bool running() const;
    const QStringList& links() const { return links_; }
    QString shownLink() const;
    int shownIndex() const { return shownIndex_; }
    int port() const;
    int clients() const;
    const QString& error() const { return error_; }

    // This device's addresses, the likeliest first, where the platform knows
    // better than WebRemote::rank() (Android's LocalAddresses.java).
    void setAddressProvider(std::function<QStringList()> provider);
    void setVolumeControl(WebRemote::VolumeControl control);
    void systemVolumeChanged();

public slots:
    void setEnabled(bool on);
    // A new key: the links given out before stop working, open pages too.
    void newCode();
    void showNextLink();
    // The addresses anew. A view calls it every few seconds while it shows
    // the links: a hotspot coming up isn't told of everywhere.
    void refreshAddresses();

signals:
    void enabledChanged();
    void runningChanged();
    void linksChanged();
    void shownLinkChanged();
    void shownIndexChanged();
    void portChanged();
    void clientsChanged();
    void errorChanged();

private:
    void start();
    void stop();
    void updateLinks();
    void setError(const QString& error);
    void refreshInterfaces();

    App::Core& core_;
    WebRemote::Api api_;
    WebRemote::HttpServer server_;
    std::function<QStringList()> addressProvider_;
    QList<WebRemote::Interface> interfaces_;
    QElapsedTimer interfacesAge_;
    QStringList links_;
    QStringList hosts_;
    int shownIndex_ = -1;
    QString error_;
};

} // namespace ViewModel
