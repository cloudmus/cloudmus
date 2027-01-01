#include <QElapsedTimer>
#include <QNetworkProxy>
#include <QPointer>
#include <QTcpSocket>
#include <QTest>

#include <memory>
#include <vector>

#include "HttpServer.h"

namespace Tests {

using namespace WebRemote;

namespace {

constexpr QByteArrayView kGet("GET / HTTP/1.1\r\nHost: localhost\r\n\r\n");
constexpr QByteArrayView kGetClose("GET / HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n");

class Client : public QTcpSocket {
public:
    explicit Client(const HttpServer& server)
    {
        setProxy(QNetworkProxy::NoProxy);
        connect(this, &QTcpSocket::readyRead, this, [this]() { received += readAll(); });
        connectToHost(QHostAddress::LocalHost, server.port());
    }

    QByteArray received;
};

} // namespace

class WebRemoteServerTest : public QObject {
    Q_OBJECT

private slots:
    void readsOneRequestByteByByte()
    {
        HttpServer server;
        QVERIFY(server.listen(0));
        int requests = 0;
        Request parsed;
        server.setHandler([&](Exchange* exchange) {
            ++requests;
            parsed = exchange->request();
            exchange->respond({ 200, "text/plain", "first" });
            exchange->respond({ 500, "text/plain", "second" });
        });

        Client client(server);
        QTRY_COMPARE(client.state(), QTcpSocket::ConnectedState);
        const QByteArray head = "post /caf%C3%A9/%252F?q=a%26b HTTP/1.1\r\nHost: localhost\r\n"
                                "X-FiElD: \tvalue \t\r\nContent-Length: 5\r\nConnection: close\r\n\r\n";
        for (const char byte : head) {
            QCOMPARE(client.write(&byte, 1), 1);
            client.flush();
            QCoreApplication::processEvents();
        }
        for (const char byte : QByteArray("body")) {
            QCOMPARE(client.write(&byte, 1), 1);
            client.flush();
            QCoreApplication::processEvents();
        }
        QCOMPARE(requests, 0);
        client.write("!" + kGet.toByteArray());

        QTRY_COMPARE(client.state(), QTcpSocket::UnconnectedState);
        QCOMPARE(requests, 1);
        QCOMPARE(parsed.method, QByteArray("POST"));
        QCOMPARE(parsed.path, QString::fromUtf8("/caf\xc3\xa9/%2F"));
        QCOMPARE(parsed.query.queryItemValue("q", QUrl::FullyDecoded), QString("a&b"));
        QCOMPARE(parsed.headers.value("x-field"), QByteArray("value"));
        QCOMPARE(parsed.body, QByteArray("body!"));
        QCOMPARE(parsed.peer, QHostAddress(QHostAddress::LocalHost));
        QCOMPARE(parsed.local, QHostAddress(QHostAddress::LocalHost));
        QVERIFY(client.received.startsWith("HTTP/1.1 200 "));
        QVERIFY(client.received.contains("\r\nContent-Length: 5\r\n"));
        QVERIFY(client.received.contains("\r\nConnection: close\r\n"));
        QVERIFY(client.received.contains("\r\nX-Content-Type-Options: nosniff\r\n"));
        QVERIFY(client.received.contains("\r\nReferrer-Policy: no-referrer\r\n"));
        QVERIFY(client.received.contains("\r\nCache-Control: no-store\r\n"));
        QVERIFY(client.received.endsWith("\r\n\r\nfirst"));
    }

    void rejectsBadRequests_data()
    {
        QTest::addColumn<QByteArray>("wire");
        QTest::addColumn<int>("status");
        const auto row = [](const char* name, const QByteArray& request, int status = 400) {
            QTest::newRow(name) << request << status;
        };
        const QByteArray start = "POST / HTTP/1.1\r\n";
        row("method token", "G@T / HTTP/1.1\r\n\r\n");
        row("method missing", " / HTTP/1.1\r\n\r\n");
        row("extra space", "GET  / HTTP/1.1\r\n\r\n");
        row("version", "GET / HTTP/2.0\r\n\r\n");
        row("request target", "GET http://localhost/ HTTP/1.1\r\n\r\n");
        row("fragment", "GET /#abc HTTP/1.1\r\n\r\n");
        row("malformed escape", "GET /%GG HTTP/1.1\r\n\r\n");
        row("NUL", "GET /%00 HTTP/1.1\r\n\r\n");
        row("invalid UTF-8", "GET /%C0%AF HTTP/1.1\r\n\r\n");
        row("incomplete UTF-8", "GET /%E2%82 HTTP/1.1\r\n\r\n");
        row("missing colon", start + "Host localhost\r\n\r\n");
        row("whitespace before colon", start + "Host : localhost\r\n\r\n");
        row("folded header", start + "Host: localhost\r\n more\r\n\r\n");
        row("bare LF", start + "Host: local\nhost\r\n\r\n");
        row("control in value", start + "Host: local\x01host\r\n\r\n");
        row("empty length", start + "Content-Length: \r\n\r\n");
        row("negative length", start + "Content-Length: -1\r\n\r\n");
        row("signed length", start + "Content-Length: +1\r\n\r\n");
        row("length with text", start + "Content-Length: 1x\r\n\r\n");
        row("comma-joined lengths", start + "Content-Length: 1, 1\r\n\r\n");
        row("same length twice", start + "Content-Length: 1\r\ncontent-length: 1\r\n\r\n");
        row("conflicting lengths", start + "Content-Length: 1\r\nContent-Length: 2\r\n\r\n");
        row("transfer encoding", start + "Transfer-Encoding: chunked\r\n\r\n", 501);
        row("transfer encoding with length", start + "Transfer-Encoding: chunked\r\nContent-Length: 0\r\n\r\n", 501);
        row("head too large", start + "X: " + QByteArray(HttpServer::kMaxHeadBytes, 'x') + "\r\n\r\n", 431);
        row("head no terminator", QByteArray(HttpServer::kMaxHeadBytes, 'x'), 431);
        row("body too large",
            start + "Content-Length: " + QByteArray::number(HttpServer::kMaxBodyBytes + 1) + "\r\n\r\n", 413);
        row("length beyond integer range", start + "Content-Length: 99999999999999999999999\r\n\r\n", 413);
    }

    void rejectsBadRequests()
    {
        QFETCH(QByteArray, wire);
        QFETCH(int, status);
        HttpServer server;
        QVERIFY(server.listen(0));
        bool dispatched = false;
        server.setHandler([&](Exchange*) { dispatched = true; });
        Client client(server);
        client.write(wire);
        QTRY_COMPARE(client.state(), QTcpSocket::UnconnectedState);
        QVERIFY2(
            client.received.startsWith("HTTP/1.1 " + QByteArray::number(status) + ' '), client.received.constData());
        QVERIFY(client.received.contains("\r\nCache-Control: no-store\r\n"));
        QVERIFY(!dispatched);
    }

    void acceptsExactLimitsAndContinues()
    {
        HttpServer server;
        QVERIFY(server.listen(0));
        QByteArray received;
        server.setHandler([&](Exchange* exchange) {
            received = exchange->request().body;
            exchange->respond({ 204 });
        });

        Client client(server);
        const QByteArray head = "POST / HTTP/1.1\r\nConnection: close\r\nExpect: 100-Continue\r\nContent-Length: "
            + QByteArray::number(HttpServer::kMaxBodyBytes) + "\r\nX: ";
        client.write(head + QByteArray(HttpServer::kMaxHeadBytes - head.size() - 4, 'a') + "\r\n\r\n");
        QTRY_VERIFY(client.received.contains("\r\n\r\n"));
        QVERIFY(client.received.startsWith("HTTP/1.1 100 Continue\r\n"));
        QVERIFY(client.received.contains("\r\nX-Content-Type-Options: nosniff\r\n"));
        const QByteArray body(HttpServer::kMaxBodyBytes, '\0');
        client.write(body);
        QTRY_COMPARE(client.state(), QTcpSocket::UnconnectedState);
        QVERIFY(client.received.contains("\r\n\r\nHTTP/1.1 204 "));
        QCOMPARE(received, body);
    }

    void headAndResponseHeaders()
    {
        HttpServer server;
        QVERIFY(server.listen(0));
        QByteArray method;
        server.setHandler([&](Exchange* exchange) {
            method = exchange->request().method;
            exchange->respond({ 200, "text/plain\r\nX-Injected: type", "hello",
                { { "cAcHe-CoNtRoL", "max-age=10" }, { "X-Good", "value" }, { "X-Bad\r\nX-Injected", "value" },
                    { "X-Bad", "value\r\nX-Injected: header" }, { "X-Bad", "value\nX-Injected: header" },
                    { "X-Bad", "value\rX-Injected: header" }, { "Content-Length", "99" },
                    { "Connection", "keep-alive" }, { "Referrer-Policy", "unsafe-url" } } });
        });
        Client client(server);
        client.write("HEAD / HTTP/1.1\r\nConnection: close\r\n\r\n");
        QTRY_COMPARE(client.state(), QTcpSocket::UnconnectedState);
        QCOMPARE(method, QByteArray("GET"));
        QVERIFY(client.received.contains("\r\nContent-Length: 5\r\n"));
        QVERIFY(client.received.contains("\r\ncAcHe-CoNtRoL: max-age=10\r\n"));
        QVERIFY(client.received.contains("\r\nX-Good: value\r\n"));
        QVERIFY(client.received.endsWith("\r\n\r\n"));
        for (const auto& banned : { "X-Injected", "X-Bad", "no-store", "hello", "99", "keep-alive", "unsafe-url" })
            QVERIFY2(!client.received.contains(banned), client.received.constData());

        server.setHandler([](Exchange* exchange) { exchange->startEvents(); });
        Client events(server);
        events.write("HEAD /events HTTP/1.1\r\n\r\n");
        QTRY_COMPARE(events.state(), QTcpSocket::UnconnectedState);
        QVERIFY(events.received.contains("\r\nContent-Type: text/event-stream\r\n"));
        QVERIFY(!events.received.contains("Content-Length:"));
        QVERIFY(events.received.endsWith("\r\n\r\n"));
    }

    void sendsEntireLargeBody()
    {
        const QByteArray body(2 * 1024 * 1024, 'b');
        HttpServer server;
        QVERIFY(server.listen(0));
        server.setHandler([&](Exchange* exchange) { exchange->respond({ 200, "application/octet-stream", body }); });

        Client client(server);
        client.setReadBufferSize(4096);
        client.write(kGetClose.toByteArray());
        QTRY_COMPARE(client.state(), QTcpSocket::UnconnectedState);
        const qsizetype end = client.received.indexOf("\r\n\r\n");
        QVERIFY(end >= 0);
        QVERIFY(client.received.first(end).contains("Content-Length: 2097152"));
        QCOMPARE(client.received.sliced(end + 4), body);
    }

    void keepsAliveAcrossSequentialAndPipelinedRequests()
    {
        HttpServer server;
        QVERIFY(server.listen(0));
        QList<QString> paths;
        QPointer<Exchange> first;
        server.setHandler([&](Exchange* exchange) {
            paths.append(exchange->request().path);
            if (paths.size() == 1)
                first = exchange;
            else
                exchange->respond({ 200, "text/plain", exchange->request().path.toUtf8() });
        });

        Client client(server);
        client.write(kGet.toByteArray());
        QTRY_VERIFY(first);
        first->respond({ 204 });
        QTRY_VERIFY(client.received.startsWith("HTTP/1.1 204 "));
        QCOMPARE(client.state(), QTcpSocket::ConnectedState);
        QTRY_VERIFY(first.isNull());
        client.write("POST /second HTTP/1.1\r\nContent-Length: 4\r\n\r\nbody"
                     "GET /third HTTP/1.1\r\nConnection: keep-alive, CLOSE\r\n\r\n"
                     "GET /discard HTTP/1.1\r\n\r\n");
        QTRY_COMPARE(client.state(), QTcpSocket::UnconnectedState);
        QCOMPARE(paths, (QList<QString> { "/", "/second", "/third" }));
        QVERIFY(client.received.contains("/secondHTTP/1.1 200 "));
        QVERIFY(client.received.endsWith("\r\n\r\n/third"));
    }

    void closesIdleConnectionsAndHttp10()
    {
        HttpServer server;
        server.setTimeoutsForTest(250, HttpServer::kKeepAliveMs);
        QVERIFY(server.listen(0));
        server.setHandler([](Exchange* exchange) { exchange->respond({ 204 }); });
        Client idle(server);
        idle.write(kGet.toByteArray());
        QTRY_VERIFY(idle.received.startsWith("HTTP/1.1 204 "));
        QCOMPARE(idle.state(), QTcpSocket::ConnectedState);
        QTRY_COMPARE(idle.state(), QTcpSocket::UnconnectedState);
        QCOMPARE(idle.received.count("HTTP/1.1 "), 1);

        Client old(server);
        old.write("GET / HTTP/1.0\r\n\r\n");
        QTRY_COMPARE(old.state(), QTcpSocket::UnconnectedState);
        QVERIFY(old.received.startsWith("HTTP/1.0 204 "));
        QVERIFY(old.received.contains("Connection: close"));
    }

    void usesOneDeadlineForTheWholeRequest()
    {
        HttpServer server;
        server.setTimeoutsForTest(250, HttpServer::kKeepAliveMs);
        QVERIFY(server.listen(0));
        bool dispatched = false;
        server.setHandler([&](Exchange*) { dispatched = true; });
        Client client(server);
        QTRY_COMPARE(client.state(), QTcpSocket::ConnectedState);
        client.write("POST / HTTP/1.1\r\nContent-Length: 20\r\n\r\n");
        QElapsedTimer time;
        time.start();
        while (client.state() == QTcpSocket::ConnectedState && time.elapsed() < 1500) {
            client.write("x");
            QTest::qWait(40);
        }
        QCOMPARE(client.state(), QTcpSocket::UnconnectedState);
        QVERIFY(client.received.startsWith("HTTP/1.1 408 "));
        QVERIFY(!dispatched);
        QVERIFY(server.isListening());
    }

    void limitsConnectionsAndChecksThePeer()
    {
        HttpServer server;
        QVERIFY(server.listen(0));
        int checked = 0;
        server.setPeerFilter([&](const QHostAddress& peer) {
            ++checked;
            return peer == QHostAddress::LocalHost;
        });

        std::vector<std::unique_ptr<Client>> clients;
        for (int i = 0; i < HttpServer::kMaxConnections; ++i) {
            auto client = std::make_unique<Client>(server);
            if (client->state() != QTcpSocket::ConnectedState)
                QVERIFY(client->waitForConnected(1000));
            clients.push_back(std::move(client));
            QCoreApplication::processEvents();
        }
        QTRY_COMPARE(checked, HttpServer::kMaxConnections);
        Client extra(server);
        QTRY_COMPARE(extra.state(), QTcpSocket::UnconnectedState);
        QVERIFY(extra.received.isEmpty());
        QCOMPARE(checked, HttpServer::kMaxConnections);

        clients.back()->abort();
        QTRY_COMPARE(server.connections_.size(), HttpServer::kMaxConnections - 1);
        server.setPeerFilter([&](const QHostAddress&) {
            ++checked;
            return false;
        });
        Client rejected(server);
        QTRY_COMPARE(rejected.state(), QTcpSocket::UnconnectedState);
        QVERIFY(rejected.received.isEmpty());
        QCOMPARE(checked, HttpServer::kMaxConnections + 1);
    }

    void fallsBackFromATakenPort()
    {
        HttpServer first;
        QVERIFY(first.listen(0));
        QVERIFY(first.port() != 0);

        HttpServer second;
        QVERIFY(second.listen(first.port()));
        QVERIFY(second.port() != 0);
        QVERIFY(second.port() != first.port());

        const quint16 port = first.port();
        first.close();
        QVERIFY(!first.isListening());
        QVERIFY(first.listen(port));
        QCOMPARE(first.port(), port);
    }

    void streamsEventsAndStopsOnPeerDisconnect()
    {
        HttpServer server;
        server.setTimeoutsForTest(HttpServer::kRequestTimeoutMs, 20);
        QVERIFY(server.listen(0));
        QPointer<Exchange> stream;
        int closed = 0;
        server.setHandler([&](Exchange* exchange) {
            stream = exchange;
            connect(exchange, &Exchange::closed, this, [&]() { ++closed; });
            exchange->startEvents({ { "X-Stream", "test" } });
            exchange->sendEvent("player", "{\"playing\":true}");
        });
        Client client(server);
        client.write(kGet.toByteArray());
        QTRY_VERIFY(client.received.contains("event: player\ndata: {\"playing\":true}\n\n"));
        QTRY_VERIFY(client.received.contains(": \n\n"));
        QVERIFY(client.received.contains("\r\nContent-Type: text/event-stream\r\n"));
        QVERIFY(client.received.contains("\r\nX-Stream: test\r\n"));
        QVERIFY(client.received.contains("\r\nCache-Control: no-store\r\n"));
        QVERIFY(!client.received.contains("Content-Length:"));
        QVERIFY(stream->isStreaming());

        client.abort();
        QTRY_VERIFY(stream.isNull());
        server.close();
        QCOMPARE(closed, 1);
    }

    void dropsAStreamWithTooMuchQueued()
    {
        HttpServer server;
        QVERIFY(server.listen(0));
        int closed = 0;
        server.setHandler([&](Exchange* exchange) {
            connect(exchange, &Exchange::closed, this, [&, exchange]() {
                ++closed;
                QVERIFY(!exchange->isStreaming());
                server.dropConnections();
            });
            exchange->startEvents();
            const QByteArray event(HttpServer::kMaxQueuedBytes / 2, 'x');
            exchange->sendEvent("first", event);
            QVERIFY(exchange->isStreaming());
            exchange->sendEvent("second", event);
            QVERIFY(!exchange->isStreaming());
            exchange->sendEvent("third", { });
        });
        Client client(server);
        client.write(kGet.toByteArray());
        QTRY_COMPARE(closed, 1);
        QTRY_COMPARE(client.state(), QTcpSocket::UnconnectedState);
        QVERIFY(server.isListening());
    }

    void answersLaterAndToleratesAClientThatLeft()
    {
        HttpServer server;
        QVERIFY(server.listen(0));
        QPointer<Exchange> pending;
        int closed = 0;
        server.setHandler([&](Exchange* exchange) {
            pending = exchange;
            connect(exchange, &Exchange::closed, this, [&]() { ++closed; });
        });

        Client first(server);
        first.write(kGetClose.toByteArray());
        QTRY_VERIFY(pending);
        const auto answer = [](const QPointer<Exchange>& exchange) {
            if (exchange)
                exchange->respond({ 200, "text/plain", "later" });
        };
        QTimer::singleShot(0, this, [answer, waiting = pending]() { answer(waiting); });
        QTRY_COMPARE(first.state(), QTcpSocket::UnconnectedState);
        QVERIFY(first.received.endsWith("\r\n\r\nlater"));
        QTRY_VERIFY(pending.isNull());

        Client second(server);
        second.write(kGet.toByteArray());
        QTRY_VERIFY(pending);
        const auto waiting = pending;
        second.abort();
        QTRY_VERIFY(waiting.isNull());
        answer(waiting);
        QCOMPARE(closed, 2);
    }

    void closesDuringHandlerAndClosedSlot()
    {
        auto server = std::make_unique<HttpServer>();
        QVERIFY(server->listen(0));
        QPointer<Exchange> pending;
        int closed = 0;
        server->setHandler([&](Exchange* exchange) {
            pending = exchange;
            connect(exchange, &Exchange::closed, this, [&, exchange]() {
                ++closed;
                exchange->respond({ 200 });
                server->close();
                server.reset();
            });
            exchange->startEvents();
            server->close();
            exchange->sendEvent("ignored", { });
        });
        Client client(*server);
        client.write(kGet.toByteArray());
        QTRY_VERIFY(!server);
        QTRY_VERIFY(pending.isNull());
        QTRY_COMPARE(client.state(), QTcpSocket::UnconnectedState);
        QCOMPARE(closed, 1);
    }
};

QObject* makeWebRemoteServerTest() { return new WebRemoteServerTest; }

} // namespace Tests

#include "WebRemoteServerTest.moc"
