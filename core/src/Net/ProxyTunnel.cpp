#include "ProxyTunnel.h"

#include <QHostAddress>
#include <QList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>

namespace Net {

namespace {

constexpr int kTimeoutMs = 20000;
constexpr int kMaxHead = 16 * 1024;
constexpr qint64 kBuffer = 256 * 1024;

// One connection of the browser's. Owns both sockets, and itself goes with
// the first of them to close, once what it had sent is passed on.
class Connection : public QObject {
public:
    Connection(QTcpSocket* client, const QNetworkProxy& proxy, QObject* parent)
        : QObject(parent)
        , client_(client)
        , upstream_(new QTcpSocket(this))
    {
        client_->setParent(this);
        client_->setReadBufferSize(kBuffer);
        upstream_->setReadBufferSize(kBuffer);
        upstream_->setProxy(proxy);

        connect(client_, &QTcpSocket::readyRead, this, &Connection::fromClient);
        connect(client_, &QTcpSocket::bytesWritten, this, [this]() { pump(upstream_, client_); });
        connect(client_, &QTcpSocket::disconnected, this, [this]() { closed(client_, upstream_); });
        connect(upstream_, &QTcpSocket::connected, this, &Connection::established);
        connect(upstream_, &QTcpSocket::readyRead, this, [this]() { pump(upstream_, client_); });
        connect(upstream_, &QTcpSocket::bytesWritten, this, [this]() { pump(client_, upstream_); });
        connect(upstream_, &QTcpSocket::disconnected, this, [this]() { closed(upstream_, client_); });
        connect(upstream_, &QTcpSocket::errorOccurred, this, [this]() {
            if (!established_)
                refuse("502 Bad Gateway");
        });
        QTimer::singleShot(kTimeoutMs, this, [this]() {
            if (!established_)
                refuse("504 Gateway Timeout");
        });
        fromClient();
    }

private:
    void fromClient()
    {
        if (established_) {
            pump(client_, upstream_);
            return;
        }
        if (asked_)
            return; // what follows the request waits for the connection
        head_ += client_->read(kMaxHead + 1 - head_.size());
        const qsizetype end = head_.indexOf("\r\n\r\n");
        if (end < 0) {
            if (head_.size() > kMaxHead)
                refuse("431 Request Header Fields Too Large");
            return;
        }
        asked_ = true;
        const QList<QByteArray> request = head_.left(head_.indexOf("\r\n")).split(' ');
        early_ = head_.mid(end + 4);
        if (request.size() != 3 || request[0] != "CONNECT") {
            refuse("405 Method Not Allowed");
            return;
        }
        // host:port, [v6]:port.
        const QUrl target(QStringLiteral("tcp://") + QString::fromLatin1(request[1]), QUrl::StrictMode);
        if (!target.isValid() || target.host().isEmpty() || target.port() <= 0) {
            refuse("400 Bad Request");
            return;
        }
        upstream_->connectToHost(target.host(), quint16(target.port()));
    }

    void established()
    {
        established_ = true;
        client_->write("HTTP/1.1 200 Connection established\r\n\r\n");
        if (!early_.isEmpty())
            upstream_->write(early_);
        early_.clear();
        pump(client_, upstream_);
        pump(upstream_, client_);
    }

    // No more is taken from one side than the other is getting rid of.
    void pump(QTcpSocket* from, QTcpSocket* to)
    {
        if (!established_ || to->state() != QAbstractSocket::ConnectedState)
            return;
        const qint64 room = kBuffer - to->bytesToWrite();
        if (room > 0 && from->bytesAvailable() > 0)
            to->write(from->read(room));
        if (from->state() == QAbstractSocket::UnconnectedState && from->bytesAvailable() == 0)
            to->disconnectFromHost();
    }

    void closed(QTcpSocket* side, QTcpSocket* other)
    {
        if (established_ && other->state() == QAbstractSocket::ConnectedState) {
            pump(side, other);
            return; // gone when the other side is
        }
        if (other->state() == QAbstractSocket::UnconnectedState || !established_)
            deleteLater();
    }

    void refuse(const char* status)
    {
        if (refused_)
            return;
        refused_ = true;
        upstream_->abort();
        client_->write(QByteArray("HTTP/1.1 ") + status + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        client_->disconnectFromHost();
    }

    QTcpSocket* client_;
    QTcpSocket* upstream_;
    QByteArray head_;
    QByteArray early_; // sent along with the request, ahead of the answer
    bool asked_ = false;
    bool established_ = false;
    bool refused_ = false;
};

} // namespace

ProxyTunnel::ProxyTunnel(QNetworkProxy proxy, QObject* parent)
    : QObject(parent)
    , proxy_(std::move(proxy))
    , server_(new QTcpServer(this))
{
    // Its own listening isn't to go through the application's proxy.
    server_->setProxy(QNetworkProxy::NoProxy);
    connect(server_, &QTcpServer::newConnection, this, [this]() {
        while (QTcpSocket* client = server_->nextPendingConnection())
            serve(client);
    });
}

bool ProxyTunnel::listen() { return server_->listen(QHostAddress::LocalHost); }

quint16 ProxyTunnel::port() const { return server_->serverPort(); }

void ProxyTunnel::serve(QTcpSocket* client) { new Connection(client, proxy_, this); }

} // namespace Net
