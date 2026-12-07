#pragma once

#include <QNetworkProxy>
#include <QObject>

class QTcpServer;
class QTcpSocket;

namespace Net {

// An HTTP proxy on this machine that passes everything on through a source's
// proxy, for a sign-in browser: those can't give a SOCKS5 proxy a password.
// Only CONNECT, which is all HTTPS needs; host names go to the proxy to
// resolve. It listens on the loopback address only, and only while it lives.
class ProxyTunnel : public QObject {
    Q_OBJECT

public:
    explicit ProxyTunnel(QNetworkProxy proxy, QObject* parent = nullptr);

    bool listen();
    // 0 until it listens.
    quint16 port() const;

private:
    void serve(QTcpSocket* client);

    QNetworkProxy proxy_;
    QTcpServer* server_;
};

} // namespace Net
