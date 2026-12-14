#pragma once

#include <QObject>
#include <QString>

#include <memory>
#include <optional>

#include "Engine.h"
#include "Models.h"
#include "ProxyRouting.h"
#include "RpcMethods.h"

namespace Net {
class ProxyTunnel;
}

namespace SignIn {

// One `browser` sign-in (docs/protocol.md §10.2) carried out in an Engine. It
// knows no service: everything comes from the method. One of the signals ends
// it, and only one.
class Session : public QObject {
    Q_OBJECT

public:
    Session(AuthMethod method, QString title, Net::Connection connection, std::unique_ptr<Engine> engine,
        QObject* parent = nullptr);
    ~Session() override;

    void start();
    void raise();

signals:
    void finished(const AuthBrowserResult& result);
    void cancelled();
    void failed(const QString& error);

private:
    void handleCookies(const QMap<QString, QString>& headers, const QString& userAgent);
    bool isSignedIn(const QMap<QString, QString>& headers) const;
    void fail(const QString& error);

    const AuthMethod method_;
    const QString title_;
    const Net::Connection connection_;
    // Outlives the engine, which connects through it.
    std::unique_ptr<Net::ProxyTunnel> tunnel_;
    std::unique_ptr<Engine> engine_;
    QString lastUrl_;
    std::optional<QString> reachedUrl_; // the method's doneUrlPrefix
    bool over_ = false;
};

} // namespace SignIn
