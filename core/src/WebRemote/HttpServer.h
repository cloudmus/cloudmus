#pragma once

#include <QByteArray>
#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QPair>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QUrlQuery>

#include <chrono>
#include <functional>

class QTcpServer;
class QTcpSocket;

namespace Tests {
class WebRemoteServerTest;
}

namespace WebRemote {

class HttpServer;

struct Request {
    QByteArray method; // upper case
    QString path; // decoded, without the query
    QUrlQuery query;
    QHash<QByteArray, QByteArray> headers; // names in lower case
    QByteArray body;
    std::chrono::steady_clock::time_point receivedAt;
    QHostAddress peer;
    // This device's address the client reached it by: the network that works.
    QHostAddress local;
    quint16 localPort = 0;
};

struct Response {
    int status = 200;
    QByteArray contentType = "application/json";
    QByteArray body = { };
    QList<QPair<QByteArray, QByteArray>> headers = { };
};

// One request and its answer, which may come later: either respond(), or
// startEvents() and then any number of sendEvent() (text/event-stream). Goes
// with its connection, so who answers later holds it by a QPointer.
class Exchange : public QObject {
    Q_OBJECT

public:
    const Request& request() const { return request_; }
    bool isOpen() const { return !socket_.isNull(); }
    bool isHeadRequest() const { return headOnly_; }
    // Ends the exchange; a second answer is ignored.
    void respond(const Response& response);
    void startEvents(const QList<QPair<QByteArray, QByteArray>>& headers = { });
    // `data`: one line (compact JSON). A client that doesn't read what it's
    // sent is dropped once kMaxQueuedBytes of it wait.
    void sendEvent(const QByteArray& name, const QByteArray& data);
    // Stops the event stream and lets the buffered bytes flush before closing.
    void closeGracefully();
    bool isStreaming() const { return streaming_; }

signals:
    // The client is gone, or was dropped.
    void closed();

private:
    friend class HttpServer;
    Exchange(QTcpSocket* socket, HttpServer* server);
    void onClientData();
    void nextRequest();
    int parseHead(QByteArrayView head);
    bool write(const QByteArray& bytes);
    bool writeEvent(const QByteArray& bytes);
    void finish();

    Request request_;
    QPointer<QTcpSocket> socket_;
    QPointer<HttpServer> server_;
    QTimer requestTimer_ { this };
    QTimer keepAlive_ { this };
    QByteArray head_;
    qsizetype bodyLength_ = -1;
    bool http10_ = false;
    bool closeAfterResponse_ = true;
    bool waitingForNext_ = false;
    bool idle_ = false;
    bool dispatched_ = false;
    bool headOnly_ = false;
    bool answered_ = false;
    bool streaming_ = false;
};

// A small HTTP/1.1 server for devices on the local network (docs/web-remote.md):
// sequential requests with bodies of a known length, event streams kept alive
// with a comment. No TLS and no knowledge of what it serves: the handler
// answers every request, keys included.
class HttpServer : public QObject {
    Q_OBJECT

public:
    static constexpr int kMaxHeadBytes = 16 * 1024;
    static constexpr int kMaxBodyBytes = 64 * 1024;
    static constexpr int kMaxConnections = 128;
    static constexpr int kMaxQueuedBytes = 1024 * 1024;
    // For the whole request to arrive.
    static constexpr int kRequestTimeoutMs = 15000;
    static constexpr int kKeepAliveMs = 15000;

    using Handler = std::function<void(Exchange* exchange)>;
    // Whether to talk to this address at all (see isLocalPeer()): a
    // connection from another is closed without a word.
    using PeerFilter = std::function<bool(const QHostAddress& peer)>;

    explicit HttpServer(QObject* parent = nullptr);
    ~HttpServer() override;

    void setHandler(Handler handler) { handler_ = std::move(handler); }
    void setPeerFilter(PeerFilter filter) { peerFilter_ = std::move(filter); }

    // On every interface (IPv4). `preferredPort`, or any free one if it's
    // taken. False with errorString() if neither.
    bool listen(quint16 preferredPort);
    void close(); // and every connection with it
    void dropConnections(); // goes on listening
    bool isListening() const;
    quint16 port() const;
    QString errorString() const;

private:
    friend class Exchange;
    friend class Tests::WebRemoteServerTest;
    void setTimeoutsForTest(int requestMs, int keepAliveMs)
    {
        requestTimeoutMs_ = requestMs;
        keepAliveMs_ = keepAliveMs;
    }
    void onNewConnection();

    QTcpServer* server_ = nullptr;
    Handler handler_;
    PeerFilter peerFilter_;
    QList<QPointer<Exchange>> connections_;
    int requestTimeoutMs_ = kRequestTimeoutMs;
    int keepAliveMs_ = kKeepAliveMs;
    bool shuttingDown_ = false;
};

} // namespace WebRemote
