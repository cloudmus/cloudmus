#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QMenu>
#include <QNetworkProxy>
#include <QTcpSocket>
#include <QTest>
#include <QUrl>

#include <memory>

#include "Core.h"
#include "CoverArtCache.h"
#include "DesktopCore.h"
#include "HeroPanel.h"
#include "MainWindow.h"
#include "RemoteControl.h"
#include "RemoteGuestsStrip.h"
#include "Settings.h"

namespace Tests {

namespace {

struct GuestConn {
    QTcpSocket socket;
    QByteArray buffer;

    GuestConn(int port, const QByteArray& key, const QByteArray& clientId, const QString& emoji)
    {
        const QByteArray req = "GET /api/events?animal=" + QUrl::toPercentEncoding(emoji)
            + "&manual=1 HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer " + key
            + "\r\nX-CloudMus-Client: " + clientId + "\r\n\r\n";
        socket.setProxy(QNetworkProxy::NoProxy);
        QObject::connect(&socket, &QTcpSocket::connected, &socket, [this, req]() { socket.write(req); });
        QObject::connect(&socket, &QTcpSocket::readyRead, &socket, [this]() { buffer += socket.readAll(); });
        socket.connectToHost(QHostAddress::LocalHost, quint16(port));
    }
};

// A GET whose reply isn't read.
struct GuestRequest {
    QTcpSocket socket;

    GuestRequest(int port, const QByteArray& key, const QByteArray& clientId, const QByteArray& path)
    {
        const QByteArray req = "GET " + path + " HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer " + key
            + "\r\nX-CloudMus-Client: " + clientId + "\r\n\r\n";
        socket.setProxy(QNetworkProxy::NoProxy);
        QObject::connect(&socket, &QTcpSocket::connected, &socket, [this, req]() { socket.write(req); });
        socket.connectToHost(QHostAddress::LocalHost, quint16(port));
    }
};

// A picture of it on the panel, when asked for.
void saveStrip(QWidget& hero, const QWidget& strip, const QString& name)
{
    const QString dir = qEnvironmentVariable("CLOUDMUS_REMOTE_SHOTS");
    if (dir.isEmpty())
        return;
    QTest::qWait(400);
    const QRect area(strip.mapTo(&hero, QPoint()), strip.size());
    hero.grab(area.adjusted(-20, -20, 40, 10)).save(dir + u'/' + name + QStringLiteral(".png"));
}

void sendPost(
    int port, const QByteArray& key, const QByteArray& clientId, const QByteArray& path, const QByteArray& body)
{
    QTcpSocket socket;
    socket.setProxy(QNetworkProxy::NoProxy);
    const QByteArray req = "POST " + path + " HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer " + key
        + "\r\nX-CloudMus-Client: " + clientId + "\r\nConnection: close\r\nContent-Type: application/json\r\nContent-Length: "
        + QByteArray::number(body.size()) + "\r\n\r\n" + body;
    QByteArray reply;
    QObject::connect(&socket, &QTcpSocket::connected, &socket, [&socket, req]() { socket.write(req); });
    QObject::connect(&socket, &QTcpSocket::readyRead, &socket, [&socket, &reply]() { reply += socket.readAll(); });
    socket.connectToHost(QHostAddress::LocalHost, quint16(port));
    QVERIFY(QTest::qWaitFor(
        [&]() { return socket.state() == QAbstractSocket::UnconnectedState && !reply.isEmpty(); }, 3000));
    QVERIFY(reply.startsWith("HTTP/1.1 204"));
}

} // namespace

class RemoteGuestsStripTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        configPath_ = Config::Settings().filePath();
        QFile::remove(configPath_);
        core_ = std::make_unique<App::Core>();
        core_->remoteControl().setAddressProvider([]() { return QStringList { QStringLiteral("127.0.0.1") }; });
        core_->remoteControl().setEnabled(true);
        QVERIFY(core_->remoteControl().running());
    }

    void cleanup()
    {
        hero_.reset();
        core_.reset();
        QFile::remove(configPath_);
    }

    void transitionsBetweenRowStackTrayAndActivityBubble()
    {
        Covers::CoverArtCache cache;
        hero_ = std::make_unique<Ui::HeroPanel>(&cache);
        hero_->setFillMode(true);
        hero_->setRemoteControl(&core_->remoteControl());
        hero_->resize(440, 560);
        hero_->show();
        QVERIFY(QTest::qWaitForWindowExposed(hero_.get()));

        auto* strip = hero_->findChild<Ui::RemoteGuestsStrip*>();
        QVERIFY(strip != nullptr);
        QVERIFY(!strip->isVisible());
        QCOMPARE(strip->guestCount(), 0);

        const QByteArray key = core_->settings().webRemoteKey().toLatin1();
        const int port = core_->remoteControl().port();

        // 1..3 guests: horizontal row, not stacked.
        auto g1 = std::make_unique<GuestConn>(port, key, "guest_row_0001", QStringLiteral("🦊"));
        auto g2 = std::make_unique<GuestConn>(port, key, "guest_row_0002", QStringLiteral("🐱"));
        auto g3 = std::make_unique<GuestConn>(port, key, "guest_row_0003", QStringLiteral("🐼"));
        QTRY_COMPARE(strip->guestCount(), 3);
        QVERIFY(strip->isVisible());
        QVERIFY(!strip->isStacked());
        QVERIFY(!strip->isTrayOpen());

        // One of them plays the sound along, and its network chokes.
        core_->remoteControl().setSpeakersAllowed(true);
        sendPost(port, key, "guest_row_0002", "/api/speaker", R"({"on":true})");
        QTRY_COMPARE(core_->remoteControl().speakers().size(), 2);
        saveStrip(*hero_, *strip, QStringLiteral("guests-speaker"));
        GuestRequest choking(port, key, "guest_row_0002",
            "/api/sound/none?format=opus&from=0&got=48000&size=36000&buffer=0&misses=0&took=2500");
        QTRY_VERIFY(core_->remoteControl().speakerNetwork().value(QStringLiteral("strained")).toBool());
        saveStrip(*hero_, *strip, QStringLiteral("guests-speaker-strained"));

        // Activity triggers ValueBubble and hides after ~1s.
        sendPost(port, key, "guest_row_0002", "/api/player/volume", "{\"volume\":65}");
        QTRY_VERIFY(strip->isActivityVisible());
        QCOMPARE(strip->activityText(), QStringLiteral("Volume 65%"));
        QTRY_VERIFY_WITH_TIMEOUT(!strip->isActivityVisible(), 2500);

        // 4th..6th guest: collapses into horizontal stack; clicking stack opens morphing tray.
        auto g4 = std::make_unique<GuestConn>(port, key, "guest_row_0004", QStringLiteral("🐸"));
        auto g5 = std::make_unique<GuestConn>(port, key, "guest_row_0005", QStringLiteral("🦉"));
        auto g6 = std::make_unique<GuestConn>(port, key, "guest_row_0006", QStringLiteral("🐳"));
        QTRY_COMPARE(strip->guestCount(), 6);
        QVERIFY(strip->isStacked());

        const QRect stackRect = strip->stackHitRect();
        QVERIFY(!stackRect.isEmpty());
        QTest::mouseClick(strip, Qt::LeftButton, { }, stackRect.center());
        QTRY_VERIFY(strip->isTrayOpen());

        // Clicking outside collapses the tray back to the stack.
        QTest::mouseClick(hero_.get(), Qt::LeftButton, { }, QPoint(hero_->width() - 10, 10));
        QTRY_VERIFY(!strip->isTrayOpen());

        // Dropping back to 3 guests un-stacks into row mode.
        g4.reset();
        g5.reset();
        g6.reset();
        QTRY_COMPARE(strip->guestCount(), 3);
        QVERIFY(!strip->isStacked());
    }

    void menuRemovesWebRemoteShortcutFromDesktopMainWindow()
    {
        App::DesktopCore desktopCore;
        Ui::MainWindow window(desktopCore);
        for (const QAction* action : window.findChildren<QAction*>()) {
            QVERIFY2(!action->text().contains(QStringLiteral("Remote and speakers"), Qt::CaseInsensitive),
                qPrintable(action->text()));
        }
    }

private:
    QString configPath_;
    std::unique_ptr<App::Core> core_;
    std::unique_ptr<Ui::HeroPanel> hero_;
};

QObject* makeRemoteGuestsStripTest() { return new RemoteGuestsStripTest; }

} // namespace Tests

#include "RemoteGuestsStripTest.moc"
