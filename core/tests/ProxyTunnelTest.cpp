#include <QHostAddress>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>

#include "ProxyRouting.h"
#include "ProxyTunnel.h"

namespace Tests {

namespace {

// A proxy that asks for user:pass, notes where it was told to connect, and is
// itself what's there: it echoes.
class FakeProxy : public QTcpServer {
public:
    explicit FakeProxy(bool socks5)
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this, socks5]() {
            QTcpSocket* socket = nextPendingConnection();
            connect(
                socket, &QTcpSocket::readyRead, socket, [this, socket, socks5, step = 0, in = QByteArray()]() mutable {
                    in += socket->readAll();
                    if (step == 9) {
                        socket->write(in);
                        in.clear();
                        if (hangUp)
                            socket->disconnectFromHost();
                    } else if (socks5) {
                        socks(socket, step, in);
                    } else if (const auto end = in.indexOf("\r\n\r\n"); end >= 0) {
                        target = in.split(' ').value(1);
                        authorized = in.toLower().contains(
                            "proxy-authorization: basic " + QByteArray("user:pass").toBase64().toLower());
                        in.clear();
                        step = 9;
                        if (deny) {
                            socket->write("HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\n\r\n");
                            socket->disconnectFromHost();
                        } else {
                            socket->write("HTTP/1.1 200 OK\r\n\r\n");
                        }
                    }
                });
        });
    }

    Config::ProxyConfig config(bool socks5) const
    {
        Config::ProxyConfig proxy;
        proxy.type = socks5 ? Config::ProxyConfig::Type::Socks5 : Config::ProxyConfig::Type::Http;
        proxy.host = QStringLiteral("127.0.0.1");
        proxy.port = serverPort();
        proxy.username = QStringLiteral("user");
        proxy.password = QStringLiteral("pass");
        return proxy;
    }

    QByteArray target;
    bool authorized = false;
    bool deny = false;
    bool hangUp = false;

private:
    void socks(QTcpSocket* socket, int& step, QByteArray& in)
    {
        if (step == 0 && in.size() >= 2 && in.size() >= 2 + in[1]) {
            in.clear();
            step = 1;
            socket->write(QByteArray("\x05\x02", 2));
        } else if (step == 1 && in == QByteArray("\x01\x04user\x04pass")) {
            authorized = true;
            in.clear();
            step = 2;
            socket->write(QByteArray("\x01\x00", 2));
        } else if (step == 2 && in.size() >= 5 && in[3] == 3 && in.size() >= 7 + in[4]) {
            // A name, not an address: the proxy's to resolve.
            const int port = (uchar(in[5 + in[4]]) << 8) | uchar(in[6 + in[4]]);
            target = in.mid(5, in[4]) + ':' + QByteArray::number(port);
            in.clear();
            step = 9;
            socket->write(QByteArray("\x05\x00\x00\x01\x7f\x00\x00\x01\x00\x01", 10));
        }
    }
};

struct Browser : QTcpSocket {
    explicit Browser(quint16 port)
    {
        setProxy(QNetworkProxy::NoProxy);
        connect(this, &QTcpSocket::readyRead, this, [this]() { got += readAll(); });
        connectToHost(QHostAddress(QHostAddress::LocalHost), port);
    }
    QByteArray got;
};

const QByteArray kEstablished = "HTTP/1.1 200 Connection established\r\n\r\n";

} // namespace

class ProxyTunnelTest : public QObject {
    Q_OBJECT

private slots:
    void passesOnThroughTheProxy_data()
    {
        QTest::addColumn<bool>("socks5");
        QTest::newRow("http") << false;
        QTest::newRow("socks5") << true;
    }

    void passesOnThroughTheProxy()
    {
        QFETCH(bool, socks5);
        FakeProxy proxy(socks5);
        Net::ProxyTunnel tunnel(Net::networkProxy(proxy.config(socks5)));
        QVERIFY(tunnel.listen());
        Browser browser(tunnel.port());
        // The head in two pieces, and the first bytes on its heels.
        browser.write("CONNECT nowhere.invalid:443 HTT");
        QTest::qWait(50);
        browser.write("P/1.1\r\nHost: nowhere.invalid\r\n\r\nearly");
        QTRY_COMPARE(browser.got, kEstablished + "early");
        QCOMPARE(proxy.target, QByteArray("nowhere.invalid:443"));
        QVERIFY(proxy.authorized);

        browser.got.clear();
        QByteArray big;
        for (int i = 0; big.size() < 3 * 1024 * 1024; ++i)
            big += QByteArray::number(i);
        browser.write(big);
        QTRY_COMPARE_WITH_TIMEOUT(browser.got.size(), big.size(), 10000);
        QVERIFY(browser.got == big);

        proxy.hangUp = true;
        browser.got.clear();
        browser.write("last");
        QTRY_COMPARE(browser.state(), QAbstractSocket::UnconnectedState);
        QCOMPARE(browser.got, QByteArray("last"));
        QTRY_COMPARE(tunnel.children().size(), 1); // the server alone
    }

    void aBrowserLeavingTakesItsConnectionAway()
    {
        FakeProxy proxy(false);
        Net::ProxyTunnel tunnel(Net::networkProxy(proxy.config(false)));
        QVERIFY(tunnel.listen());
        Browser browser(tunnel.port());
        browser.write("CONNECT nowhere.invalid:443 HTTP/1.1\r\n\r\n");
        QTRY_COMPARE(browser.got, kEstablished);
        browser.abort();
        QTRY_COMPARE(tunnel.children().size(), 1);
    }

    void refuses_data()
    {
        QTest::addColumn<QByteArray>("request");
        QTest::addColumn<QByteArray>("status");
        QTest::newRow("denied") << QByteArray("CONNECT nowhere.invalid:443 HTTP/1.1\r\n\r\n") << QByteArray("502");
        QTest::newRow("plain http") << QByteArray("GET http://nowhere.invalid/ HTTP/1.1\r\n\r\n") << QByteArray("405");
        QTest::newRow("no port") << QByteArray("CONNECT nowhere.invalid HTTP/1.1\r\n\r\n") << QByteArray("400");
        QTest::newRow("endless head") << QByteArray(20000, 'a') << QByteArray("431");
    }

    void refuses()
    {
        QFETCH(QByteArray, request);
        QFETCH(QByteArray, status);
        FakeProxy proxy(false);
        proxy.deny = true;
        Net::ProxyTunnel tunnel(Net::networkProxy(proxy.config(false)));
        QVERIFY(tunnel.listen());
        Browser browser(tunnel.port());
        browser.write(request);
        QTRY_VERIFY2(browser.got.startsWith("HTTP/1.1 " + status), browser.got.constData());
        QTRY_COMPARE(tunnel.children().size(), 1);
    }

    // Never around the proxy.
    void noProxyThereIsNoConnection()
    {
        Config::ProxyConfig config;
        {
            FakeProxy gone(false);
            config = gone.config(false);
        }
        QTcpServer target;
        QVERIFY(target.listen(QHostAddress::LocalHost));
        Net::ProxyTunnel tunnel(Net::networkProxy(config));
        QVERIFY(tunnel.listen());
        Browser browser(tunnel.port());
        browser.write("CONNECT 127.0.0.1:" + QByteArray::number(target.serverPort()) + " HTTP/1.1\r\n\r\n");
        QTRY_VERIFY(browser.got.startsWith("HTTP/1.1 502"));
        QVERIFY(!target.hasPendingConnections());
    }
};

QObject* makeProxyTunnelTest() { return new ProxyTunnelTest; }

} // namespace Tests

#include "ProxyTunnelTest.moc"
