#include <QBuffer>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkProxy>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtEndian>

#include <QTest>
#include <cmath>
#include <numbers>
#include <random>

#ifdef Q_OS_LINUX
#include <fcntl.h>
#include <sys/resource.h>
#include <unistd.h>
#endif

#include "Core.h"
#include "FakeBackend.h"
#include "FakeUpstream.h"
#include "Guests.h"
#include "Paths.h"
#include "PcmDecoder.h"
#include "ProxyRouting.h"
#include "Speakers.h"
#include "TestSupport.h"
#include "Texts.h"
#include "TrackCache.h"

namespace Tests {
namespace {

const QString kSource = QStringLiteral("fake");

struct Reply {
    QByteArray raw;

    int status() const { return raw.mid(9, 3).toInt(); }
    QByteArray head() const { return raw.left(raw.indexOf("\r\n\r\n")); }
    QByteArray body() const { return raw.mid(raw.indexOf("\r\n\r\n") + 4); }
    QJsonObject object() const { return QJsonDocument::fromJson(body()).object(); }
    int soundFrames() const
    {
        const QByteArray name = "\r\nX-Sound-Frames: ";
        const auto start = head().indexOf(name);
        return start < 0 ? -1 : head().sliced(start + name.size()).split('\r').first().toInt();
    }
};

class Client : public QObject {
public:
    Client(int port, const QByteArray& method, const QByteArray& target, const QByteArray& key,
        const QByteArray& headers = { }, const QByteArray& body = { })
    {
        QByteArray request
            = method + ' ' + target + " HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n" + headers;
        if (!key.isEmpty())
            request += "Authorization: Bearer " + key + "\r\n";
        if (method == "POST")
            request += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
        request += "\r\n" + body;
        socket.setProxy(QNetworkProxy::NoProxy);
        connect(&socket, &QTcpSocket::connected, this, [this, request] { socket.write(request); });
        connect(&socket, &QTcpSocket::readyRead, this, [this] { reply.raw += socket.readAll(); });
        socket.connectToHost(QHostAddress::LocalHost, quint16(port));
    }

    bool closed() const { return socket.state() == QAbstractSocket::UnconnectedState; }

    QTcpSocket socket;
    Reply reply;
};

QByteArray encoded(const QJsonObject& object) { return QJsonDocument(object).toJson(QJsonDocument::Compact); }

QJsonObject rowAt(const QJsonObject& page, int index) { return page.value("entries").toArray().at(index).toObject(); }

QJsonObject trackAt(const QJsonObject& page, int index) { return rowAt(page, index).value("track").toObject(); }

class FakeCalibrationCapture : public WebRemote::MicrophoneCapture {
public:
    QVariantList devices() override
    {
        return { QVariantMap { { "id", "synthetic" }, { "name", "Synthetic capture" }, { "bluetooth", false } } };
    }

    QString start(const QString& id, double maximumSeconds) override
    {
        if (id != "synthetic")
            return QStringLiteral("no_microphone");
        if (!refusal.isEmpty())
            return refusal;
        ++starts;
        recording = {};
        recording.firstSample = Playback::SoundTimeline::Clock::now();
        recording.sampleRate = 48000;
        recording.samples.resize(size_t(maximumSeconds * recording.sampleRate));
        return {};
    }

    bool interrupted() const override { return lostSamples; }
    float takePeak() override { return peak; }
    Recording recorded() const override { return recording; }

    Recording stop() override
    {
        ++stops;
        return std::exchange(recording, {});
    }

    Recording recording;
    int starts = 0;
    int stops = 0;
    bool lostSamples = false;
    float peak = 0;
    QString refusal;
};

Track privateTrack(int index)
{
    Track track { };
    track.id = QStringLiteral("private-track-id-%1").arg(index);
    track.title = QStringLiteral("Song %1").arg(index);
    track.durationMs = 30000;
    track.location = QStringLiteral("/home/owner/recognizable-private.mp3");
    track.webUrl = QStringLiteral("https://example.invalid/private-track");
    track.liked = true;
    track.disliked = false;
    track.artists = { { QStringLiteral("private-artist-id"), QStringLiteral("Singer") } };
    track.album = Album { QStringLiteral("private-album-id"), QStringLiteral("Record"), std::nullopt };
    return track;
}

} // namespace

class WebRemoteApiTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        const Config::Settings settings;
        configPath_ = settings.filePath();
        QSettings config(configPath_, QSettings::IniFormat);
        for (const auto& key : config.allKeys())
            oldSettings_.insert(key, config.value(key));
        config.remove(QStringLiteral("webRemote"));
        config.sync();

        snapshotPath_ = QFileInfo(configPath_).absolutePath() + QStringLiteral("/active-playlist.json");
        QFile snapshot(snapshotPath_);
        if (snapshot.open(QIODevice::ReadOnly)) {
            oldSnapshot_ = snapshot.readAll();
            snapshot.close();
            snapshot.remove();
        }
        Config::Settings clean;
        clean.setLastActivePlaylist({ });
        clean.setLastActiveTrack({ }, -1);
        clean.setLastActivePositionMs(0);
        clean.setResumePlaybackAtStartup(false);
        clean.setDisabledSources({ });
        clean.setDisabledSearchSources({ });
        clean.setShuffle(false);
        installFakeBackendManifest();
    }

    void cleanup()
    {
        stop();
        QSettings config(configPath_, QSettings::IniFormat);
        config.clear();
        for (auto it = oldSettings_.cbegin(); it != oldSettings_.cend(); ++it)
            config.setValue(it.key(), it.value());
        config.sync();
        oldSettings_.clear();
        QFile snapshot(snapshotPath_);
        if (!oldSnapshot_.isNull() && snapshot.open(QIODevice::WriteOnly))
            snapshot.write(oldSnapshot_);
        else
            snapshot.remove();
        oldSnapshot_.clear();
        installFakeBackendManifest();
    }

    void accessAndStaticFiles()
    {
        start();
        const QList<QByteArray> api {
            "/api/hello",
            "/api/events",
            "/api/queue",
            "/api/search?q=rock",
            "/api/artist/unknown",
            "/api/album/unknown",
            "/api/cover/unknown",
            "/api/track/unknown",
            "/api/source-icon/unknown",
            "/api/player/play",
            "/api/player/pause",
            "/api/player/next",
            "/api/player/previous",
            "/api/player/seek",
            "/api/player/volume",
            "/api/player/shuffle",
            "/api/player/repeat",
            "/api/queue/play",
            "/api/queue/remove",
            "/api/queue/move",
            "/api/queue/add",
            "/api/unknown",
        };
        for (const auto& path : api) {
            for (const QByteArray& supplied : QList<QByteArray> { { }, "wrong" }) {
                const Reply reply = request("GET", path, supplied);
                QCOMPARE(reply.status(), 401);
                QCOMPARE(reply.object().value("error").toString(), QStringLiteral("key"));
                QVERIFY(reply.head().contains("Cache-Control: no-store"));
            }
        }
        const QList<QByteArray> files {
            "/",
            "/app.js",
            "/style.css",
            "/sync/awake.js",
            "/sync/clock.js",
            "/sync/decode.js",
            "/sync/pcm.js",
            "/sync/speaker.js",
            "/fonts/Manrope-Regular.ttf",
            "/fonts/Manrope-SemiBold.ttf",
            "/fonts/Manrope-Bold.ttf",
            "/icons/logo.svg",
            "/icons/add.svg",
            "/icons/album.svg",
            "/icons/arrow_back.svg",
            "/icons/close.svg",
            "/icons/cloud_off.svg",
            "/icons/delete.svg",
            "/icons/expand_more.svg",
            "/icons/history.svg",
            "/icons/more_vert.svg",
            "/icons/music_note.svg",
            "/icons/pause.svg",
            "/icons/person.svg",
            "/icons/play_arrow.svg",
            "/icons/playlist_add.svg",
            "/icons/playlist_play.svg",
            "/icons/remove.svg",
            "/icons/repeat.svg",
            "/icons/repeat_one.svg",
            "/icons/search.svg",
            "/icons/shuffle.svg",
            "/icons/skip_next.svg",
            "/icons/skip_previous.svg",
            "/icons/speaker.svg",
            "/icons/volume_down.svg",
            "/icons/volume_up.svg",
        };
        const QByteArray hosts = " http://127.0.0.1:" + QByteArray::number(remote().port())
            + " http://192.168.42.1:" + QByteArray::number(remote().port());
        for (const auto& file : files) {
            const Reply reply = request("GET", file);
            QCOMPARE(reply.status(), 200);
            QVERIFY(!reply.body().isEmpty());
            QVERIFY(reply.head().contains("Content-Security-Policy: default-src 'none';"));
            QVERIFY(reply.head().contains("connect-src 'self'" + hosts + ";"));
            QVERIFY(reply.head().contains("frame-ancestors 'none'"));
        }
        for (const QByteArray path : { "/index.html", "/icons/cloud.svg", "/icons/unknown.svg",
                 "/fonts/Manrope-Medium.ttf", "/icons/../app.js", "/%2e%2e/app.js", "/icons/%2e%2e/icons/logo.svg" })
            QCOMPARE(request("GET", path).status(), 404);
        QCOMPARE(request("POST", "/", { }, "{}", { }).status(), 405);
        QCOMPARE(request("GET", "/api/player/play", key()).status(), 405);
        QCOMPARE(request("POST", "/api/events", key(), "{}").status(), 405);
        QCOMPARE(request("HEAD", "/api/queue", key()).status(), 405);
        for (const QByteArray body : { "null", "[]", "{}", "{\"volume\":\"40\"}", "{\"volume\":5.2}",
                 "{\"volume\":101}", "{\"volume\":0,\"extra\":1}" })
            QCOMPARE(post("/api/player/volume", body).status(), 400);
    }

    void streamsAndKeyRotation()
    {
        start();
        const QByteArray old = key();
        Client events(remote().port(), "GET", "/api/events", old);
        QTRY_COMPARE(remote().clients(), 1);
        QTRY_VERIFY(events.reply.body().contains("event: player\ndata: "));
        QVERIFY(events.reply.body().contains("event: queue\ndata: "));
        QVERIFY(events.reply.head().contains("Content-Type: text/event-stream"));
        QVERIFY(events.reply.head().contains("Cache-Control: no-store"));
        QCOMPARE(post("/api/player/volume", "{\"volume\":40}").status(), 204);
        QCOMPARE(core_->nowPlaying().volume(), 40);
        QCOMPARE(remote().speakers().first().toMap().value("volume").toInt(), 100);
        QTRY_VERIFY(events.reply.body().contains("\"volume\":40"));
        remote().setSpeakerVolume({}, -1);
        QCOMPARE(core_->nowPlaying().volume(), 40);
        QCOMPARE(remote().speakers().first().toMap().value("volume").toInt(), 0);
        int level = 21;
        remote().setVolumeControl({ [&] { return level; },
            [&](int volume) {
                level = volume;
                remote().systemVolumeChanged();
            } });
        QTRY_VERIFY(events.reply.body().contains("\"volume\":21"));
        QCOMPARE(post("/api/player/volume", "{\"volume\":33}").status(), 204);
        QCOMPARE(level, 33);
        QCOMPARE(remote().speakers().first().toMap().value("volume").toInt(), 0);
        QTRY_VERIFY(events.reply.body().contains("\"volume\":33"));
        remote().setSpeakerVolume({}, 101);
        QCOMPARE(level, 33);
        QCOMPARE(remote().speakers().first().toMap().value("volume").toInt(), 100);
        QCOMPARE(core_->nowPlaying().volume(), 40);
        level = 32;
        remote().systemVolumeChanged();
        QCOMPARE(remote().speakers().first().toMap().value("volume").toInt(), 100);
        level = -1;
        auto sent = events.reply.body().size();
        remote().systemVolumeChanged();
        QTRY_VERIFY(events.reply.body().mid(sent).contains("event: player\ndata: "));
        QVERIFY(events.reply.body().mid(sent).contains("\"volume\":40"));
        sent = events.reply.body().size();
        QCOMPARE(post("/api/player/volume", "{\"volume\":73}").status(), 204);
        QCOMPARE(level, -1);
        QCOMPARE(core_->nowPlaying().volume(), 73);
        QTRY_VERIFY(events.reply.body().mid(sent).contains("event: player\ndata: "));
        QVERIFY(events.reply.body().mid(sent).contains("\"volume\":73"));
        sent = events.reply.body().size();
        core_->playback().loadQueue({ { kSource, privateTrack(0) } }, 0);
        QTRY_VERIFY(events.reply.body().mid(sent).contains("event: queue\n"));
        QVERIFY(events.reply.body().mid(sent).contains("\"total\":1"));
        remote().newCode();
        QVERIFY(key() != old);
        QCOMPARE(remote().clients(), 0);
        QTRY_VERIFY(events.closed());
        QCOMPARE(request("GET", "/api/hello", old).status(), 401);
        QCOMPARE(get("/api/hello").status(), 200);
    }

    void speakerPermissionsAndClock()
    {
        start();
        const QByteArray guest = "X-CloudMus-Client: speakerA\r\n";
        const QByteArray other = "X-CloudMus-Client: speakerB\r\n";
        Client events(remote().port(), "GET", "/api/events", key(), guest);
        Client spectator(remote().port(), "GET", "/api/events", key(), other);
        QTRY_COMPARE(remote().clients(), 2);
        QVERIFY(!remote().speakersAllowed());
        QCOMPARE(request("GET", "/api/time", { }, { }, guest).status(), 401);
        QCOMPARE(get("/api/time").status(), 400);
        const auto before = WebRemote::steadyMilliseconds(Playback::SoundTimeline::Clock::now());
        const auto time = request("GET", "/api/time", key(), { }, guest);
        const auto after = WebRemote::steadyMilliseconds(Playback::SoundTimeline::Clock::now());
        QCOMPARE(time.status(), 200);
        QVERIFY(time.object().value("serverReceive").toDouble() >= before);
        QVERIFY(time.object().value("serverSend").toDouble() >= time.object().value("serverReceive").toDouble());
        QVERIFY(time.object().value("serverSend").toDouble() <= after);
        const auto configure = [&](const QByteArray& body) {
            return request("POST", "/api/speaker", key(), body, guest);
        };
        QCOMPARE(configure(R"({"on":true})").object().value("error").toString(), QStringLiteral("speakers_off"));
        remote().setSpeakersAllowed(true);
        QVERIFY(core_->settings().webRemoteSpeakersAllowed());
        QCOMPARE(configure(R"({"place":"wrong"})").status(), 400);
        QCOMPARE(configure(R"({"on":true,"place":"rearLeft","offsetMs":-91.25})").status(), 204);
        QTRY_VERIFY(speaker(events).value("on").toBool());
        QCOMPARE(speaker(events).value("place").toString(), QStringLiteral("rearLeft"));
        QCOMPARE(speaker(events).value("offsetMs").toDouble(), -91.25);
        QCOMPARE(speaker(events).value("places").toArray().size(), 9);
        QCOMPARE(speaker(events).value("recipe").toObject().value("delayMs").toInt(), 15);
        QVERIFY(speaker(spectator).isEmpty());
        QCOMPARE(request("GET", "/api/sound/missing?from=0&frames=1", key(), { }, other).status(), 403);
        QCOMPARE(request("GET", "/api/sound/missing?from=0&frames=1", key(), { }, guest).status(), 410);
        const auto tell = [&](const QByteArray& body, const QByteArray& client) {
            return request("POST", "/api/speaker/telemetry", key(), body, client).status();
        };
        QCOMPARE(tell("{}", other), 403);
        QCOMPARE(tell("[]", guest), 400);
        QCOMPARE(tell("{\"events\":\"" + QByteArray(9000, 'a') + "\"}", guest), 400);
        // It can't break out of its line of the log.
        QTest::ignoreMessage(QtInfoMsg, R"(speake {"status":"a\nb"})");
        QCOMPARE(tell(R"({"status":"a\nb"})", guest), 204);
        int accepted = 1;
        while (accepted < 100 && tell("{}", guest) == 204)
            ++accepted;
        QCOMPARE(accepted, 30);
        QCOMPARE(configure(R"({"on":false})").status(), 204);
        QTRY_COMPARE(speaker(events), (QJsonObject { { "on", false } }));
        QCOMPARE(configure(R"({"on":true})").status(), 204);
        QTRY_VERIFY(speaker(events).value("on").toBool());
        QCOMPARE(speaker(events).value("offsetMs").toDouble(), -91.25);
        remote().setSpeakersAllowed(false);
        QTRY_COMPARE(speaker(events), (QJsonObject { { "on", false } }));

        remote().setSpeakersAllowed(true);
        QCOMPARE(configure(R"({"on":true})").status(), 204);
        events.socket.abort();
        QTRY_COMPARE(remote().clients(), 1);
        QCOMPARE(request("GET", "/api/sound/missing?from=0&frames=1", key(), { }, guest).status(), 403);
        QCOMPARE(configure(R"({"on":true})").status(), 400);

        Client returning(remote().port(), "GET", "/api/events", key(), guest);
        QTRY_COMPARE(remote().clients(), 2);
        QCOMPARE(configure(R"({"on":true})").status(), 204);
        remote().disconnectGuest(QStringLiteral("speakerA"));
        QTRY_COMPARE(speaker(returning), (QJsonObject { { "on", false } }));
        QTRY_VERIFY(returning.closed());

        Client manual(remote().port(), "GET", "/api/events?manual=1", key(), guest);
        QTRY_COMPARE(remote().clients(), 2);
        QCOMPARE(configure(R"({"on":true})").status(), 204);
        remote().blockGuest(QStringLiteral("speakerA"));
        QTRY_COMPARE(speaker(manual), (QJsonObject { { "on", false } }));
        QTRY_VERIFY(manual.closed());

        QCOMPARE(request("POST", "/api/speaker", key(), R"({"on":true})", other).status(), 204);
        remote().newCode();
        QTRY_VERIFY(spectator.closed());
        QCOMPARE(request("GET", "/api/sound/missing?from=0&frames=1", key(), { }, other).status(), 403);
    }

    void theOwnerSwitchesAGuestOnAndOffAsASpeaker()
    {
        start();
        const QByteArray guest = "X-CloudMus-Client: speakerA\r\n";
        Client first(remote().port(), "GET", "/api/events", key(), guest);
        QTRY_COMPARE(remote().clients(), 1);
        Client second(remote().port(), "GET", "/api/events", key(), guest);
        QTRY_VERIFY(second.reply.raw.contains("event: player\n"));
        const QString id = QStringLiteral("speakerA");
        const auto asked = [](const Client& client) { return client.reply.raw.count("event: speaker-ask\n"); };
        remote().setGuestIsSpeaker(id, true);
        remote().setSpeakersAllowed(true);
        remote().setGuestIsSpeaker(QStringLiteral("nobody"), true);
        QCOMPARE(asked(second), 0);
        remote().setGuestIsSpeaker(id, true);
        QTRY_COMPARE(asked(second), 1);
        QCOMPARE(asked(first), 0);

        QSignalSpy told(&remote(), &ViewModel::RemoteControl::guestActivity);
        QCOMPARE(request("POST", "/api/speaker", key(), R"({"waiting":true})", guest).status(), 204);
        QCOMPARE(told.size(), 1);
        QCOMPARE(told[0][0].toString(), id);
        QCOMPARE(remote().speakers().size(), 1);

        QCOMPARE(request("POST", "/api/speaker", key(), R"({"on":true})", guest).status(), 204);
        QCOMPARE(remote().speakers().size(), 2);
        remote().setGuestIsSpeaker(id, true);
        remote().setGuestIsSpeaker(id, false);
        QCOMPARE(remote().speakers().size(), 1);
        QTRY_COMPARE(speaker(second), (QJsonObject { { "on", false } }));
        QCOMPARE(asked(second), 1);
    }

    void speakerRecipesStayWithinFullScale()
    {
        const auto& places = WebRemote::speakerPlaces();
        for (const auto& place : places) {
            const auto& mix = place.mix;
            QVERIFY(qAbs(mix.left[0]) + qAbs(mix.left[1]) <= 1);
            QVERIFY(qAbs(mix.right[0]) + qAbs(mix.right[1]) <= 1);
            if (QByteArrayView(place.id) != "stereo")
                QCOMPARE(mix.left, mix.right);
        }
        QCOMPARE(WebRemote::speakerPlace("front")->mix.left, (std::array<double, 2> { 0.5, 0.5 }));
        const auto& rear = *WebRemote::speakerPlace("rear");
        QCOMPARE(rear.mix.left[0], -rear.mix.left[1]);
        const auto& left = WebRemote::speakerPlace("rearLeft")->mix.left;
        const auto& right = WebRemote::speakerPlace("rearRight")->mix.left;
        QCOMPARE(left[1] / left[0], -0.7);
        QCOMPARE(right[0] / right[1], -0.7);
        QVERIFY(rear.mix.highpassHz > 0);
        QCOMPARE(rear.delayMs, 15);
        QVERIFY(WebRemote::speakerPlace("subwoofer")->mix.lowpassHz > 0);
    }

    void ownerManagesSpeakersInJoiningOrder()
    {
        start();
        const auto own = [&] { return remote().speakers().first().toMap(); };
        QCOMPARE(own().value("place").toString(), QStringLiteral("stereo"));
        QVERIFY(own().value("own").toBool());
        QVERIFY(own().value("id").toString().isEmpty());
        QCOMPARE(own().value("offsetMs").toDouble(), 0.0);
        QCOMPARE(remote().speakerOffsetMaxMs(), 1000);
        QCOMPARE(remote().speakerOffsetStepMs(), 5);
        QStringList places;
        for (const auto& entry : remote().speakerPlaces())
            places.append(entry.toMap().value("place").toString());
        QCOMPARE(places.join(','), QStringLiteral("frontLeft,center,frontRight,front,stereo,subwoofer,rearLeft,rear,rearRight"));

        QSignalSpy changed(&remote(), &ViewModel::RemoteControl::speakersChanged);
        remote().setSpeakerPlace({}, "center");
        QCOMPARE(changed.size(), 1);
        QCOMPARE(own().value("place").toString(), QStringLiteral("center"));
        QCOMPARE(Config::Settings().webRemoteSpeakerPlace(), QStringLiteral("center"));
        remote().setSpeakerOffset({}, -1725);
        QCOMPARE(own().value("offsetMs").toDouble(), -1000.0);
        QCOMPARE(Config::Settings().webRemoteSpeakerOffsetMs(), -1000.0);
        changed.clear();
        remote().setSpeakerPlace({}, "invalid");
        QCOMPARE(changed.size(), 0);
        remote().setSpeakersAllowed(true);

        const QByteArray a = "X-CloudMus-Client: speakerA\r\n";
        const QByteArray b = "X-CloudMus-Client: speakerB\r\n";
        Client eventsA(remote().port(), "GET", "/api/events", key(), a);
        Client eventsB(remote().port(), "GET", "/api/events", key(), b);
        QTRY_COMPARE(remote().clients(), 2);
        QCOMPARE(changed.size(), 0);
        QCOMPARE(request("POST", "/api/speaker", key(), R"({"on":true,"offsetMs":-1600})", b).status(), 204);
        QCOMPARE(request("POST", "/api/speaker", key(), R"({"on":true})", a).status(), 204);
        QCOMPARE(changed.size(), 2);
        QCOMPARE(remote().speakers().at(1).toMap().value("id").toString(), QStringLiteral("speakerB"));
        QCOMPARE(remote().speakers().at(2).toMap().value("id").toString(), QStringLiteral("speakerA"));
        QCOMPARE(remote().speakers().at(1).toMap().value("offsetMs").toDouble(), -1000.0);
        QCOMPARE(request("POST", "/api/guest", key(), R"({"animal":"🐼"})", b).status(), 204);
        QCOMPARE(remote().speakers().at(1).toMap().value("emoji").toString(), QStringLiteral("🐼"));
        remote().setSpeakerPlace("speakerB", "rearRight");
        remote().setSpeakerOffset("speakerB", 1999);
        QTRY_COMPARE(speaker(eventsB).value("place").toString(), QStringLiteral("rearRight"));
        QTRY_COMPARE(speaker(eventsB).value("offsetMs").toDouble(), 1000.0);
        QCOMPARE(speaker(eventsA).value("place").toString(), QStringLiteral("stereo"));
        QCOMPARE(changed.size(), 5);
        remote().setSpeakerOffset("speakerB", 1000);
        QCOMPARE(changed.size(), 5);
        QCOMPARE(request("POST", "/api/speaker", key(), R"({"on":false})", b).status(), 204);
        QTRY_COMPARE(speaker(eventsB), (QJsonObject { { "on", false } }));
        QVERIFY(!eventsB.closed());
        QCOMPARE(changed.size(), 6);
        QCOMPARE(remote().speakers().size(), 2);

        stop();
        start();
        QCOMPARE(own().value("place").toString(), QStringLiteral("center"));
        QCOMPARE(own().value("offsetMs").toDouble(), -1000.0);
        QSettings config(configPath_, QSettings::IniFormat);
        config.setValue("webRemote/speakerPlace", "unknown");
        config.sync();
        QCOMPARE(Config::Settings().webRemoteSpeakerPlace(), QStringLiteral("stereo"));
    }

    void restsOnceNothingPlaysForLong()
    {
        start();
        remote().setSpeakersAllowed(true);
        core_->playback().setOutput("null", 0);
        auto& player = core_->playback().audioPlayer();
        QVERIFY(!remote().resting());
        const QByteArray guest = "X-CloudMus-Client: speakerA\r\n";
        Client events(remote().port(), "GET", "/api/events", key(), guest);
        QTRY_COMPARE(remote().clients(), 1);
        QCOMPARE(request("POST", "/api/speaker", key(), R"({"on":true})", guest).status(), 204);
        QVERIFY(player.continuousOutput());

        QSignalSpy changed(&remote(), &ViewModel::RemoteControl::restingChanged);
        remote().setRestAfter(400);
        // What an open page sends by itself doesn't put it off.
        while (!remote().resting() && changed.isEmpty()) {
            QCOMPARE(request("GET", "/api/time", key(), { }, guest).status(), 200);
            QTest::qWait(20);
        }
        QVERIFY(remote().resting());
        QVERIFY(!player.continuousOutput());
        QCOMPARE(remote().clients(), 1);
        QVERIFY(speaker(events).value("on").toBool());

        // A guest does something.
        QCOMPARE(request("POST", "/api/player/volume", key(), R"({"volume":50})", guest).status(), 204);
        QVERIFY(!remote().resting());
        QVERIFY(player.continuousOutput());
        QTRY_VERIFY(remote().resting());

        // One who joins meanwhile doesn't start the output.
        QCOMPARE(request("POST", "/api/speaker", key(), R"({"on":false})", guest).status(), 204);
        QCOMPARE(request("POST", "/api/speaker", key(), R"({"on":true})", guest).status(), 204);
        QVERIFY(!player.continuousOutput());

        // Never while the music plays, however long.
        QTemporaryDir directory;
        const auto path = directory.filePath("long.wav");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(FakeUpstream::silence(12));
        file.close();
        auto track = privateTrack(1);
        track.durationMs = 12000;
        core_->playback().loadQueue({ { kSource, track, false, path } }, 0);
        QTRY_VERIFY(core_->nowPlaying().playing());
        QVERIFY(!remote().resting());
        QVERIFY(player.continuousOutput());
        QTest::qWait(1000);
        QVERIFY(!remote().resting());
        QTRY_VERIFY(speaker(events).contains("anchor"));

        // Letting go of the output keeps the place in the paused track.
        core_->nowPlaying().pause();
        QTRY_VERIFY(remote().resting());
        QVERIFY(!player.continuousOutput());
        const auto position = core_->nowPlaying().positionMs();
        QVERIFY(position > 500);
        QTRY_VERIFY(!speaker(events).contains("anchor"));
        core_->nowPlaying().play();
        QTRY_VERIFY(speaker(events).contains("anchor"));
        QVERIFY(player.continuousOutput());
        QVERIFY(core_->nowPlaying().positionMs() >= position - 300);
        QVERIFY(core_->nowPlaying().positionMs() < position + 3000);
    }

    void compressedSpeakerChunks()
    {
        using Playback::PcmDecoder;
        using WebRemote::SoundFormat;
        start();
        auto& playback = core_->playback();
        playback.setOutput("null", 0);
        playback.setVolume(0);
        const auto& opus = WebRemote::soundFormat(SoundFormat::Opus);
        const auto& flac = WebRemote::soundFormat(SoundFormat::Flac);
        // A single FLAC block decodes in FFmpeg, but libmpv's initial
        // refresh seek can skip it. Keep the short last chunk two blocks long.
        const int total = 2 * opus.chunk + 5400;
        constexpr int rate = PcmDecoder::sampleRate;
        constexpr int stride = PcmDecoder::bytesPerFrame;
        auto wav = FakeUpstream::silence(0, rate, 2);
        const auto headerSize = wav.size();
        wav.resize(headerSize + total * stride);
        qToLittleEndian(quint32(wav.size() - 8), wav.data() + 4);
        qToLittleEndian(quint32(total * stride), wav.data() + headerSize - 4);
        for (int frame = 0; frame < total; ++frame) {
            const double t = double(frame) / rate;
            const auto left = qint16(9500 * std::sin(2 * std::numbers::pi * (265 * t + 870 * t * t))
                + 7500 * std::sin(2 * std::numbers::pi * (1100 * t + 300 * t * t)));
            const auto right = qint16(9000 * std::sin(2 * std::numbers::pi * (420 * t + 545 * t * t))
                + 7000 * std::sin(2 * std::numbers::pi * (1350 * t + 478 * t * t)));
            auto* sample = wav.data() + headerSize + frame * stride;
            qToLittleEndian(left, sample);
            qToLittleEndian(right, sample + 2);
        }
        const auto pcm = wav.sliced(headerSize);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath("speaker.wav");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(wav), wav.size());
        file.close();
        auto track = privateTrack(0);
        track.durationMs = total * 1000 / rate;
        playback.loadQueue({ { kSource, track, false, path } }, 0);
        QTRY_VERIFY(playback.isPlaying());
        playback.togglePause();

        const QByteArray guest = "X-CloudMus-Client: speaker-formats\r\n";
        Client events(remote().port(), "GET", "/api/events", key(), guest);
        QTRY_COMPARE(remote().clients(), 1);
        remote().setSpeakersAllowed(true);
        const auto configure
            = [&](const QByteArray& body) { return request("POST", "/api/speaker", key(), body, guest).status(); };
        const auto format = [&] { return speaker(events).value("format").toObject(); };
        const auto advertised = [&] { return format().value("name").toString(); };
        QCOMPARE(remote().speakerFormat(), QStringLiteral("opus"));
        QSettings config(configPath_, QSettings::IniFormat);
        config.setValue("webRemote/speakerFormat", "unknown");
        config.sync();
        QCOMPARE(remote().speakerFormat(), QStringLiteral("opus"));
        QCOMPARE(configure(R"({"on":true})"), 204);
        QTRY_COMPARE(advertised(), QStringLiteral("pcm"));
        QCOMPARE(configure(R"({"formats":["unknown"]})"), 204);
        QTRY_COMPARE(advertised(), QStringLiteral("pcm"));
        QCOMPARE(configure(R"({"formats":["unknown","flac"]})"), 204);
        QTRY_COMPARE(advertised(), QStringLiteral("flac"));
        QCOMPARE(configure(R"({"formats":["unknown","opus","flac"]})"), 204);
        QTRY_COMPARE(advertised(), QStringLiteral("opus"));
        QCOMPARE(format().value("chunk").toInt(), opus.chunk);
        QCOMPARE(format().value("lead").toInt(), opus.lead);
        QTRY_COMPARE(speaker(events).value("totalFrames").toInt(), total);
        const auto handle = speaker(events).value("stream");
        QVERIFY(handle.isString());
        const auto base = "/api/sound/" + handle.toString().toLatin1();
        const auto getSound = [&](const QByteArray& query) { return request("GET", base + query, key(), { }, guest); };

        QCOMPARE(getSound("?from=1&format=opus").status(), 400);
        QCOMPARE(getSound("?from=1&format=flac").status(), 400);
        const auto unknown = getSound("?from=0&format=unknown");
        QCOMPARE(unknown.status(), 415);
        QCOMPARE(unknown.object().value("error"), QJsonValue("format"));
        QCOMPARE(request("GET", "/api/sound/missing?from=0&format=opus", key(), { }, guest).status(), 410);
        QCOMPARE(getSound("?from=0&frames=2&format=pcm").body(), pcm.first(2 * stride));

        QSignalSpy changed(&remote(), &ViewModel::RemoteControl::speakerFormatChanged);
        remote().setSpeakerFormat("flac");
        QCOMPARE(changed.size(), 1);
        QCOMPARE(Config::Settings().webRemoteSpeakerFormat(), QStringLiteral("flac"));
        QTRY_COMPARE(advertised(), QStringLiteral("flac"));
        QCOMPARE(format().value("chunk").toInt(), flac.chunk);
        QCOMPARE(format().value("lead").toInt(), 0);
        QCOMPARE(speaker(events).value("stream"), handle);
        QCOMPARE(remote().speakers().first().toMap().value("format").toString(), QString());
        QCOMPARE(remote().speakers().at(1).toMap().value("format").toString(), QStringLiteral("flac"));
        QCOMPARE(configure(R"({"offsetMs":5})"), 204);
        QTRY_COMPARE(speaker(events).value("offsetMs").toInt(), 5);
        QCOMPARE(advertised(), QStringLiteral("flac"));
        QCOMPARE(configure(R"({"formats":[]})"), 204);
        QTRY_COMPARE(advertised(), QStringLiteral("pcm"));

        for (const auto* codec : { &opus, &flac }) {
            const auto name = QString(codec->name).toLatin1();
            const auto url = [&](int first) {
                return "?format=" + name + "&from=" + QByteArray::number(first)
                    + "&frames=ignored&took=invalid&got=-1&size=overflow&buffer=250&misses=0";
            };
            const int last = total / codec->chunk * codec->chunk;
            for (const int first : { 0, codec->chunk, last }) {
                const auto reply = getSound(url(first));
                const int valid = std::min(total - first, codec->chunk);
                QCOMPARE(reply.status(), 200);
                QCOMPARE(reply.soundFrames(), valid);
                const int decodedFrames
                    = codec->format == SoundFormat::Flac ? valid : codec->lead + codec->chunk + codec->tail;
                QByteArray decoded;
                decodeSound(directory.path(), *codec, reply.body(), decodedFrames, &decoded);
                const auto original = pcm.mid(first * stride, valid * stride);
                if (codec->format == SoundFormat::Flac) {
                    QCOMPARE(decoded, original);
                    continue;
                }
                const auto chunk = decoded.mid(codec->lead * stride, valid * stride);
                QCOMPARE(chunk.size(), original.size());
                const auto sample = [](const QByteArray& bytes, int frame, int channel = 0) {
                    return double(qFromLittleEndian<qint16>(bytes.constData() + frame * stride + channel * 2));
                };
                int peak = 0;
                double best = -1;
                const int span = std::min(valid / 4, 600);
                for (int lag = -span; lag <= span; ++lag) {
                    double xy = 0, xx = 0, yy = 0;
                    for (int frame = span; frame < valid - span; frame += 3) {
                        const auto x = sample(original, frame);
                        const auto y = sample(chunk, frame + lag);
                        xy += x * y;
                        xx += x * x;
                        yy += y * y;
                    }
                    const auto correlation = xy / std::sqrt(xx * yy);
                    if (correlation > best) {
                        best = correlation;
                        peak = lag;
                    }
                }
                QCOMPARE(peak, 0);
                QCOMPARE_GT(best, 0.98);
                constexpr int edge = rate / 200;
                for (const int begin : { 0, valid - edge }) {
                    double error = 0, power = 0;
                    for (int frame = begin; frame < begin + edge; ++frame) {
                        for (int channel = 0; channel < 2; ++channel) {
                            const auto expect = sample(original, frame, channel);
                            const auto delta = sample(chunk, frame, channel) - expect;
                            error += delta * delta;
                            power += expect * expect;
                        }
                    }
                    QCOMPARE_LT(std::sqrt(error / power), 0.15);
                }
            }
            const auto past = getSound(url(last + codec->chunk));
            QCOMPARE(past.status(), 200);
            QCOMPARE(past.soundFrames(), 0);
            QVERIFY(past.body().isEmpty());

            QByteArray window;
            if (codec->tail) {
                window = QByteArray(codec->lead * stride, char(0));
                window.append(pcm.first((codec->chunk + codec->tail) * stride));
            } else {
                window = pcm.first(codec->chunk * stride);
            }
            QList<qint64> times;
            QElapsedTimer elapsed;
            for (int repeat = 0; repeat < 7; ++repeat) {
                elapsed.start();
                const auto bytes = WebRemote::encodeSound(codec->format, window);
                times.append(elapsed.nsecsElapsed());
                QVERIFY(!bytes.isEmpty());
            }
            std::ranges::sort(times);
            qInfo() << name << "median encode, ms:" << times.at(times.size() / 2) / 1e6;
        }
    }

    void speakerVolumeDoesNotChangeStreamOrTiming()
    {
        Config::Settings().setQuietVolume(30);
        start();
        auto& playback = core_->playback();
        playback.setOutput("null", 0);
        auto& now = core_->nowPlaying();
        now.setQuiet(false);
        now.setVolume(100);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath("volume.wav");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const auto wav = FakeUpstream::silence(30);
        QCOMPARE(file.write(wav), wav.size());
        file.close();
        playback.loadQueue({ { kSource, privateTrack(0), false, path } }, 0);
        QTRY_VERIFY(playback.isPlaying());

        remote().setSpeakersAllowed(true);
        const QByteArray guest = "X-CloudMus-Client: speakerA\r\n";
        Client events(remote().port(), "GET", "/api/events", key(), guest);
        QTRY_COMPARE(remote().clients(), 1);
        const auto configure = [&](const QByteArray& body) { return request("POST", "/api/speaker", key(), body, guest); };
        QCOMPARE(configure(R"({"on":true,"place":"rear"})").status(), 204);
        QTRY_VERIFY(speaker(events).contains("anchor") && speaker(events).contains("stream"));
        const auto initial = speaker(events);
        const auto level = [&] { return speaker(events).value("volume").toInt(-1); };
        const auto left = [&] { return speaker(events).value("recipe").toObject().value("left").toArray(); };
        QCOMPARE(level(), 100);
        QCOMPARE(left(), (QJsonArray { 0.3, -0.3 }));

        remote().setSpeakerVolume("speakerA", -10);
        QTRY_COMPARE(level(), 0);
        QCOMPARE(left(), (QJsonArray { 0, 0 }));
        QCOMPARE(speaker(events).value("stream"), initial.value("stream"));
        QCOMPARE(speaker(events).value("revision"), initial.value("revision"));
        QVERIFY(speaker(events).contains("anchor"));
        QVERIFY(speaker(events).value("on").toBool());

        for (const int percent : { 10, 20, 30, 40, 56, 41, 50 })
            remote().setSpeakerVolume("speakerA", percent);
        QTRY_COMPARE(level(), 50);
        QCOMPARE(left(), (QJsonArray { 0.0375, -0.0375 }));
        QCOMPARE(speaker(events).value("stream"), initial.value("stream"));
        QCOMPARE(speaker(events).value("revision"), initial.value("revision"));
        QCOMPARE(remote().speakers().at(1).toMap().value("volume").toInt(), 50);
        QCOMPARE(remote().speakers().first().toMap().value("volume").toInt(), 100);

        const auto gain = [&] { return left().first().toDouble(); };
        const auto expected = [](int master) { return 0.0375 * WebRemote::speakerVolumeGain(master); };
        const auto beforeDrag = events.reply.body().size();
        for (int master = 100; master >= 0; --master)
            now.setVolume(master);
        QTRY_COMPARE(gain(), 0.0);
        const int dragEvents = events.reply.body().mid(beforeDrag).count("event: speaker\ndata: ");
        QVERIFY(dragEvents > 0 && dragEvents < 10);
        QCOMPARE(level(), 50);
        QCOMPARE(speaker(events).value("stream"), initial.value("stream"));
        QCOMPARE(speaker(events).value("revision"), initial.value("revision"));
        QVERIFY(speaker(events).contains("anchor"));

        QCOMPARE(post("/api/player/volume", R"({"volume":80})").status(), 204);
        QTRY_COMPARE_LT(std::abs(gain() - expected(80)), 0.000001);
        now.setQuiet(true);
        const int quiet = now.volume();
        QTRY_VERIFY(gain() < expected(80) - 0.000001 && gain() > expected(quiet) + 0.000001);
        QTRY_COMPARE_LT(std::abs(gain() - expected(quiet)), 0.000001);
        now.setQuiet(false);
        QTRY_COMPARE_LT(std::abs(gain() - expected(80)), 0.000001);
        playback.setDucked(true);
        QTest::qWait(420);
        QCOMPARE_LT(std::abs(gain() - expected(80)), 0.000001);
        playback.setDucked(false);
        QCOMPARE(speaker(events).value("revision"), initial.value("revision"));

        // The system's volume is this device's alone: the remote sets the
        // player's for everyone, and the system's again once they're gone.
        int system = 56;
        remote().setVolumeControl({ [&] { return system; }, [&](int value) { system = value; } });
        QCOMPARE(post("/api/player/volume", R"({"volume":70})").status(), 204);
        QCOMPARE(system, 56);
        QCOMPARE(now.volume(), 70);
        QTRY_COMPARE_LT(std::abs(gain() - expected(70)), 0.000001);
        system = 20;
        remote().systemVolumeChanged();
        QTest::qWait(150);
        QCOMPARE_LT(std::abs(gain() - expected(70)), 0.000001);
        QCOMPARE(playback.audioPlayer().volume(), 70);

        remote().setSpeakerVolume({}, 30);
        QCOMPARE(remote().speakers().first().toMap().value("volume").toInt(), 30);
        QCOMPARE(Config::Settings().webRemoteSpeakerTrim(), 30);
        QCOMPARE(now.volume(), 70);
        QCOMPARE(system, 20);
        QCOMPARE(level(), 50);
        QCOMPARE_LT(std::abs(gain() - expected(70)), 0.000001);

        QCOMPARE(configure(R"({"volume":42.5})").status(), 400);
        QCOMPARE(configure(R"({"volume":-13})").status(), 204);
        QTRY_COMPARE(level(), 0);
        QCOMPARE(configure(R"({"on":false})").status(), 204);
        QCOMPARE(post("/api/player/volume", R"({"volume":33})").status(), 204);
        QCOMPARE(system, 33);
        QCOMPARE(now.volume(), 70);
        QCOMPARE(configure(R"({"on":true,"volume":75})").status(), 204);
        QTRY_COMPARE(level(), 75);
        QCOMPARE_LT(std::abs(gain() - 0.1265625 * WebRemote::speakerVolumeGain(70)), 0.000001);

        stop();
        start();
        QCOMPARE(remote().speakers().first().toMap().value("volume").toInt(), 30);
        QCOMPARE(core_->nowPlaying().volume(), 70);
    }

    void aTestSoundIsPlayedWhereItIsAskedFor()
    {
        start();
        core_->playback().setOutput("null", 0);
        remote().setSpeakersAllowed(true);
        const QByteArray guest = "X-CloudMus-Client: speakerA\r\n";
        Client events(remote().port(), "GET", "/api/events", key(), guest);
        QTRY_COMPARE(remote().clients(), 1);
        remote().testSpeaker("speakerA");
        QVERIFY(remote().testedSpeakers().isEmpty()); // it isn't one yet
        QCOMPARE(request("POST", "/api/speaker", key(), R"({"on":true,"volume":0})", guest).status(), 204);
        QTRY_VERIFY(speaker(events).value("on").toBool());
        QVERIFY(!speaker(events).contains("test"));

        remote().testSpeaker("speakerA");
        QCOMPARE(remote().testedSpeakers(), QStringList { "speakerA" });
        QTRY_VERIFY(speaker(events).contains("test"));
        const auto first = speaker(events).value("test").toObject();
        // Heard even with its volume all the way down.
        QCOMPARE_GT(first.value("gain").toDouble(), 0.05);
        remote().testSpeaker("speakerA");
        QTRY_VERIFY(speaker(events).value("test").toObject().value("number") != first.value("number"));

        remote().testSpeaker({ });
        QCOMPARE(remote().testedSpeakers(), QStringList { QString() });
        QVERIFY(!core_->playback().audioPlayer().loaded());
        QTRY_VERIFY(remote().testedSpeakers().isEmpty());
    }

    void calibrationStreamCanBeReadAsFlac()
    {
        start();
        remote().setCalibrationCapture(std::make_unique<FakeCalibrationCapture>());
        remote().setMicrophone("synthetic");
        auto& playback = core_->playback();
        playback.setOutput("null", 0);
        remote().setSpeakersAllowed(true);
        const QByteArray guest = "X-CloudMus-Client: speakerA\r\n";
        Client events(remote().port(), "GET", "/api/events", key(), guest);
        QTRY_COMPARE(remote().clients(), 1);
        QCOMPARE(
            request("POST", "/api/speaker", key(), R"({"on":true,"formats":["opus","flac"]})", guest).status(), 204);
        QTRY_COMPARE(speaker(events).value("format").toObject().value("name").toString(), QStringLiteral("opus"));

        remote().startCalibration();
        QTRY_VERIFY(speaker(events).value("calibrating").toBool() && speaker(events).contains("stream")
            && speaker(events).contains("anchor"));
        QCOMPARE(speaker(events).value("format").toObject().value("name").toString(), QStringLiteral("flac"));
        const auto& flac = WebRemote::soundFormat(WebRemote::SoundFormat::Flac);
        const auto frame = qint64(speaker(events).value("anchor").toObject().value("frame").toDouble());
        const auto from = (frame / flac.chunk + 3) * flac.chunk;
        const auto url = "/api/sound/" + speaker(events).value("stream").toString().toLatin1()
            + "?from=" + QByteArray::number(from);
        const auto plain = request("GET", url + "&frames=" + QByteArray::number(flac.chunk), key(), { }, guest);
        const auto compressed = request("GET", url + "&format=flac", key(), { }, guest);
        QCOMPARE(plain.status(), 200);
        QVERIFY(plain.body() != QByteArray(flac.chunk * Playback::PcmDecoder::bytesPerFrame, char(0)));
        QCOMPARE(compressed.status(), 200);
        QCOMPARE(compressed.soundFrames(), flac.chunk);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QByteArray decoded;
        decodeSound(directory.path(), flac, compressed.body(), flac.chunk, &decoded);
        QCOMPARE(decoded, plain.body());
        remote().cancelCalibration();
    }

    void micCalibrationFeedsGuestPcmAndRestoresPlayback()
    {
        start();
        CalibrationRoom room(*this);
        QVERIFY(remote().calibrationAvailable());
        QCOMPARE(remote().microphones().first().toMap().value("id").toString(), QString("synthetic"));
        remote().setMicrophone("synthetic");
        QCOMPARE(Config::Settings().webRemoteMicrophone(), QString("synthetic"));
        remote().startCalibration();
        QCOMPARE(remote().calibration().value("error").toString(), QString("no_speakers"));

        room.furnish();
        QVERIFY(!QTest::currentTestFailed());
        const auto& guest = room.guest;
        auto* microphone = room.microphone;
        auto& playback = core_->playback();
        const auto stream = [&] { return room.stream(); };
        const auto guestGain = [&] { return room.guestGain(); };
        const auto guestOffset = [&] { return room.guestOffset(); };
        const double chirpGain = WebRemote::speakerVolumeGain(60);
        const auto sound = [&](const QByteArray& handle, qint64 from, int frames) { return room.sound(handle, from, frames); };
        constexpr double guestDelay = room.guestDelay;
        constexpr double guestStrength = room.guestStrength;
        constexpr double playerOffset = room.playerOffset;
        constexpr int rate = room.rate;
        constexpr int matchedPlayerVolume = 37;
        // With nothing loaded it gets silence; called off before that is there.
        remote().startCalibration();
        QCOMPARE(remote().calibration().value("state").toString(), QString("running"));
        remote().cancelCalibration();
        QCOMPARE(remote().calibration().value("error").toString(), QString("interrupted"));
        QVERIFY(!playback.audioPlayer().loaded());
        const auto calibrateFromGuest
            = [&] { return request("POST", "/api/speaker/calibrate", key(), "{}", guest).status(); };
        QCOMPARE(calibrateFromGuest(), 403);
        QCOMPARE(microphone->starts, 0);

        room.loadTracks();
        QVERIFY(!QTest::currentTestFailed());
        const auto savedPosition = playback.audioPlayer().calibrationPosition()->positionMs;
        const auto shownPosition = playback.positionMs();
        const QByteArray music = stream();
        QVERIFY(!music.isEmpty());

        QSignalSpy logicalPlayback(&playback, &Playback::PlaybackController::playingChanged);
        // Whose notes are heard, one after another; "-" for silence.
        QStringList heard;
        const auto watching = connect(&remote(), &ViewModel::RemoteControl::calibrationChanged, this, [&]() {
            const auto now = remote().calibration().value("sounding").toStringList();
            const QString who = now.isEmpty() ? "-" : now.size() == 2 ? "both" : now.first().isEmpty() ? "player" : "guest";
            if (heard.isEmpty() || heard.last() != who)
                heard.append(who);
        });
        remote().startCalibration();
        QCOMPARE(remote().calibration().value("state").toString(), QString("running"));
        QTRY_VERIFY(stream() != music && room.speaker().contains("anchor"));
        const auto chirps = stream();
        QCOMPARE(remote().calibration().value("level").toDouble(), 0.0);
        QTRY_VERIFY(remote().calibration().value("silent").toBool());
        microphone->peak = 0.1f; // -20 dB on a meter from -60
        QTRY_VERIFY(std::abs(remote().calibration().value("level").toDouble() - 2 / 3.0) < 0.001);
        QVERIFY(!remote().calibration().value("silent").toBool());
        QCOMPARE(room.speaker().value("recipe").toObject().value("delayMs").toInt(), 0);
        QCOMPARE(room.speaker().value("recipe").toObject().value("left").toArray(), (QJsonArray { chirpGain, 0 }));
        QCOMPARE(room.speaker().value("volume").toInt(), 0);
        remote().setSpeakerVolume("speakerA", 50);
        QTRY_COMPARE(room.speaker().value("volume").toInt(), 50);
        QCOMPARE(remote().calibration().value("state").toString(), QString("running"));
        QCOMPARE(room.speaker().value("recipe").toObject().value("left").toArray(), (QJsonArray { chirpGain, 0 }));
        QCOMPARE(room.speaker().value("offsetMs").toDouble(), 91.75);
        QCOMPARE(sound(music, 0, 1).status(), 410);
        QCOMPARE(playback.positionMs(), shownPosition);
        QVERIFY(!playback.isPlaying());

        using Signal = WebRemote::CalibrationSignal;
        const auto signalOf = [&](const QString& id) {
            return remote().calibration().value("signals").toMap().value(id).toMap().value("db").toDouble();
        };
        room.hear(chirps, 91.75, 60, 0, 0);
        QTRY_VERIFY_WITH_TIMEOUT(guestGain() > chirpGain, 14000);
        QCOMPARE_LT(std::abs(guestGain() - WebRemote::speakerVolumeGain(88)), 0.000001);
        QCOMPARE_GT(signalOf({}), Signal::goodSignalDb);
        QCOMPARE(signalOf("speakerA"), 0.0);
        // What is tried shows at once: the loudest is the full one.
        const auto shown = [&](int row, const char* what) { return remote().speakers()[row].toMap().value(what).toDouble(); };
        QCOMPARE(shown(1, "volume"), 100.0);
        QCOMPARE(shown(0, "volume"), 68.0);
        QCOMPARE(shown(1, "offsetMs"), 91.75);
        QCOMPARE(remote().calibration().value("state").toString(), QString("running"));
        room.hear(chirps, 91.75, 60, 0, guestGain());
        QTRY_COMPARE_WITH_TIMEOUT(remote().calibration().value("limited").toStringList(), QStringList { "speakerA" }, 9000);
        QTRY_COMPARE_LT(std::abs(guestGain() - WebRemote::speakerVolumeGain(130)), 0.000001);
        QCOMPARE_GT(signalOf("speakerA"), Signal::goodSignalDb);
        QTRY_VERIFY_WITH_TIMEOUT(guestOffset() < 10, 9000);
        QCOMPARE_LT(std::abs(guestOffset() - 91.75 + guestDelay * 1000), 0.5);
        QCOMPARE_LT(std::abs(shown(1, "offsetMs") - playerOffset + guestDelay * 1000), 0.5);
        QCOMPARE(shown(0, "offsetMs"), playerOffset);
        room.hear(chirps, 91.75, matchedPlayerVolume, guestOffset() - 91.75, guestGain());
        // In step: the chord, as loud as was found and on a stream without
        // the rest. It may take a window more to be sure of the loudness.
        QTRY_VERIFY_WITH_TIMEOUT(stream() != chirps, 15000);
        const auto chord = stream();
        QCOMPARE(remote().calibration().value("state").toString(), QString("running"));
        QCOMPARE(microphone->stops, 1);
        QCOMPARE_LT(std::abs(guestGain() - WebRemote::speakerVolumeGain(130)), 0.000001);
        const auto chordPeak = [&](const QByteArray& handle) {
            const double anchorFrame = room.speaker().value("anchor").toObject().value("frame").toDouble();
            int peak = 0;
            // The anchor may be a few seconds old.
            for (int second = 0; second < 6; ++second) {
                const auto bytes = sound(handle, qint64(anchorFrame) + second * rate, rate).body();
                for (qsizetype at = 0; at + 4 <= bytes.size(); at += 4)
                    peak = std::max(peak, std::abs(int(qFromLittleEndian<qint16>(bytes.constData() + at))));
            }
            return peak / 32768.0;
        };
        QTRY_VERIFY_WITH_TIMEOUT(room.speaker().contains("anchor"), 1000);
        QCOMPARE_GT(chordPeak(chord), 0.2);
        QCOMPARE(sound(chirps, 0, 1).status(), 410);
        QTRY_VERIFY_WITH_TIMEOUT(remote().calibration().value("state").toString() != "running", 7500);
        QCOMPARE(remote().calibration().value("error").toString(), QString());
        QCOMPARE(remote().calibration().value("state").toString(), QString("done"));
        disconnect(watching);
        // Each knocks at times of its own, and all are together in the end.
        QVERIFY(heard.contains("player") && heard.contains("guest"));
        QCOMPARE(heard.last(3).join(' '), QStringLiteral("- both -"));
        QTRY_COMPARE(stream(), music);
        QCOMPARE(room.speaker().value("recipe").toObject().value("delayMs").toInt(), 15);
        QCOMPARE(room.speaker().value("volume").toInt(), 100);
        const double musicGain = 0.3 * WebRemote::speakerVolumeGain(40);
        QCOMPARE_LT(std::abs(guestGain() - musicGain), 0.000001);
        // The measured gain ratio survives normalizing the loudest trim to 100.
        const int trim = remote().speakers().first().toMap().value("volume").toInt();
        QCOMPARE_LT(std::abs(trim - qRound(100 * std::cbrt(guestStrength))), 1);
        QCOMPARE(Config::Settings().webRemoteSpeakerTrim(), trim);
        QCOMPARE(core_->nowPlaying().volume(), 40);
        QCOMPARE(remote().calibration().value("quiet").toStringList(), QStringList { "speakerA" });
        QCOMPARE(remote().calibration().value("limited").toStringList(), QStringList { "speakerA" });
        QVERIFY(!remote().calibration().value("loud").toBool());
        QVERIFY(remote().calibration().value("uneven").toStringList().isEmpty());
        QCOMPARE(remote().calibration().value("level").toDouble(), 0.0);
        QTRY_VERIFY(room.speaker().value("tooQuiet").toBool());
        QVERIFY(!room.speaker().value("calibrating").toBool());
        const double savedOffset = guestOffset();
        QCOMPARE_LT(std::abs(savedOffset - playerOffset + guestDelay * 1000), 0.5);
        QCOMPARE(remote().speakers().first().toMap().value("offsetMs").toDouble(), playerOffset);
        QCOMPARE(logicalPlayback.size(), 0);
        QCOMPARE(sound(chirps, 0, 1).status(), 410);
        QTRY_VERIFY(playback.audioPlayer().calibrationPosition());
        QTRY_COMPARE_WITH_TIMEOUT(playback.audioPlayer().calibrationPosition()->positionMs, savedPosition, 2000);
        QVERIFY(playback.audioPlayer().soundPaused());
        QCOMPARE(microphone->stops, 1);

        // Cancel after a live offset has been applied. The browser's music
        // offset and gain must both return to their saved values.
        QCOMPARE(calibrateFromGuest(), 204);
        QTRY_VERIFY(stream() != music && room.speaker().contains("anchor"));
        const auto retry = stream();
        // It's twice as loud by now, so its trim would be another one.
        room.hear(retry, savedOffset, 60, 0, 2 * guestGain());
        QTRY_VERIFY_WITH_TIMEOUT(guestGain() > chirpGain, 14000);
        QTRY_VERIFY_WITH_TIMEOUT(guestOffset() < savedOffset - 50, 9000);
        QVERIFY(shown(0, "volume") != trim);
        remote().cancelCalibration();
        QCOMPARE(shown(0, "volume"), double(trim));
        QCOMPARE(shown(1, "volume"), 100.0);
        QCOMPARE(shown(1, "offsetMs"), savedOffset);
        QCOMPARE(remote().calibration().value("error").toString(), QString("interrupted"));
        QTRY_COMPARE(stream(), music);
        QTRY_COMPARE(guestOffset(), savedOffset);
        QCOMPARE(room.speaker().value("volume").toInt(), 100);
        QCOMPARE_LT(std::abs(guestGain() - musicGain), 0.000001);
        QVERIFY(!room.speaker().value("calibrating").toBool());
        QVERIFY(room.speaker().value("tooQuiet").toBool());
        QTRY_VERIFY(playback.audioPlayer().calibrationPosition());
        QTRY_COMPARE_WITH_TIMEOUT(playback.audioPlayer().calibrationPosition()->positionMs, savedPosition, 2000);
        QCOMPARE(microphone->stops, 2);
    }

    // All is measured by then and stays.
    void aGuestLeavingDuringTheChordKeepsWhatWasFound()
    {
        start();
        CalibrationRoom room(*this);
        room.furnish();
        room.loadTracks();
        QVERIFY(!QTest::currentTestFailed());
        const auto& guest = room.guest;
        auto* microphone = room.microphone;
        auto& playback = core_->playback();
        const auto stream = [&] { return room.stream(); };
        const auto guestGain = [&] { return room.guestGain(); };
        const auto guestOffset = [&] { return room.guestOffset(); };
        const double chirpGain = WebRemote::speakerVolumeGain(60);
        const QByteArray music = stream();
        remote().setSpeakerVolume({}, 77);
        remote().startCalibration();
        QTRY_VERIFY(stream() != music && room.speaker().contains("anchor"));
        const auto again = stream();
        room.hear(again, room.guestStartOffset, 60, 0, chirpGain);
        QTRY_VERIFY_WITH_TIMEOUT(guestGain() > chirpGain, 14000);
        QTRY_VERIFY_WITH_TIMEOUT(guestOffset() < room.guestStartOffset - 50, 9000);
        room.hear(again, room.guestStartOffset, 32, guestOffset() - room.guestStartOffset, guestGain());
        QTRY_VERIFY_WITH_TIMEOUT(stream() != again, 20000);
        QCOMPARE(request("POST", "/api/speaker", key(), R"({"on":false})", guest).status(), 204);
        QCOMPARE(remote().calibration().value("state").toString(), QString("done"));
        QCOMPARE(remote().speakers().size(), 1);
        QCOMPARE(request("POST", "/api/speaker", key(), R"({"on":true})", guest).status(), 204);
        QTRY_COMPARE_LT(std::abs(guestOffset() - room.foundOffset), 0.5);
        const int newTrim = remote().speakers().first().toMap().value("volume").toInt();
        QCOMPARE_LE(std::abs(newTrim - 100 * std::cbrt(room.guestStrength)), 5);
        QTRY_VERIFY(playback.audioPlayer().calibrationPosition());
        QCOMPARE(microphone->stops, 1);
    }

    void calibrationIsInterruptedByWhatChangesThePlayback()
    {
        start();
        CalibrationRoom room(*this);
        room.furnish();
        room.loadTracks();
        QVERIFY(!QTest::currentTestFailed());
        auto* microphone = room.microphone;
        auto& playback = core_->playback();
        const auto guestGain = [&] { return room.guestGain(); };
        const double chirpGain = WebRemote::speakerVolumeGain(60);
        remote().setSpeakerVolume("speakerA", 100);
        const double musicGain = 0.3 * WebRemote::speakerVolumeGain(40);
        QTRY_COMPARE_LT(std::abs(guestGain() - musicGain), 0.000001);
        remote().startCalibration();
        QCOMPARE(remote().calibration().value("state").toString(), QString("running"));
        QTRY_COMPARE_LT(std::abs(guestGain() - chirpGain), 0.000001);
        playback.seek(5000);
        QTRY_COMPARE_LT(std::abs(guestGain() - musicGain), 0.000001);
        QCOMPARE(remote().calibration().value("error").toString(), QString("interrupted"));
        QTRY_VERIFY(playback.audioPlayer().calibrationPosition());
        QTRY_COMPARE(playback.audioPlayer().calibrationPosition()->positionMs, 5000);
        QCOMPARE(microphone->stops, 1);

        remote().startCalibration();
        QCOMPARE(remote().calibration().value("state").toString(), QString("running"));
        microphone->lostSamples = true;
        QTRY_COMPARE(remote().calibration().value("error").toString(), QString("interrupted"));
        microphone->lostSamples = false;
        QTRY_VERIFY(playback.audioPlayer().calibrationPosition());
        QCOMPARE(microphone->stops, 2);

        remote().startCalibration();
        QCOMPARE(remote().calibration().value("state").toString(), QString("running"));
        playback.next();
        QTRY_COMPARE(playback.currentTrack().id, privateTrack(1).id);
        QCOMPARE(remote().calibration().value("error").toString(), QString("interrupted"));
        QTRY_VERIFY(playback.isPlaying());
        QCOMPARE(microphone->starts, 3);
        QCOMPARE(microphone->stops, 3);

        // A track that isn't loaded yet is waited for, unless called off.
        playback.previous();
        QVERIFY(!playback.audioPlayer().calibrationPosition());
        remote().startCalibration();
        QCOMPARE(remote().calibration().value("state").toString(), QString("running"));
        QCOMPARE(microphone->starts, 3);
        remote().cancelCalibration();
        QCOMPARE(remote().calibration().value("error").toString(), QString("interrupted"));
        remote().startCalibration();
        QTRY_COMPARE(microphone->starts, 4);
        QCOMPARE(remote().calibration().value("state").toString(), QString("running"));
        remote().cancelCalibration();
        QCOMPARE(microphone->stops, 4);

        // With none at all silence takes its place, and nobody hears of a track.
        playback.audioPlayer().stop();
        QSignalSpy startedSpy(&playback.audioPlayer(), &Playback::AudioPlayer::started);
        QSignalSpy positionSpy(&playback.audioPlayer(), &Playback::AudioPlayer::positionChanged);
        QSignalSpy endSpy(&playback.audioPlayer(), &Playback::AudioPlayer::endOfFile);
        remote().startCalibration();
        QTRY_COMPARE(microphone->starts, 5);
        QTRY_VERIFY(room.speaker().contains("anchor"));
        QTRY_VERIFY(remote().calibration().value("progress").toDouble() > 0);
        remote().cancelCalibration();
        QCOMPARE(microphone->stops, 5);
        QVERIFY(!playback.audioPlayer().loaded());
        QVERIFY(!playback.audioPlayer().hasSoundInput());
        QTest::qWait(100);
        QCOMPARE(startedSpy.size(), 0);
        QCOMPARE(positionSpy.size(), 0);
        QCOMPARE(endSpy.size(), 0);
        // What is played then plays as ever.
        playback.playAt(0);
        QTRY_COMPARE(startedSpy.size(), 1);
        QTRY_VERIFY(positionSpy.size() > 0);
    }

    void theCheckUnderTheMusicIsOnlyThereWhenAskedFor()
    {
        start();
        auto capture = std::make_unique<FakeCalibrationCapture>();
        auto* microphone = capture.get();
        remote().setCalibrationCapture(std::move(capture));
        remote().setMicrophone("synthetic");
        auto& playback = core_->playback();
        playback.setOutput("null", 0);
        playback.setEdges(0, 0);
        QTemporaryDir directory;
        const auto path = directory.filePath("noise.wav");
        auto wav = FakeUpstream::silence(60, 48000, 2);
        std::mt19937 random(3);
        for (qsizetype at = 44; at < wav.size(); at += 2)
            qToLittleEndian(qint16(int(random() % 8000) - 4000), wav.data() + at);
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(wav) == wav.size());
        file.close();
        auto track = privateTrack(0);
        track.durationMs = 60000;
        playback.loadQueue({ { kSource, track, false, path } }, 0);
        QTRY_VERIFY(playback.isPlaying());

        remote().setSpeakersAllowed(true);
        const QByteArray guest = "X-CloudMus-Client: speakerA\r\n";
        Client events(remote().port(), "GET", "/api/events", key(), guest);
        QTRY_COMPARE(remote().clients(), 1);
        QCOMPARE(request("POST", "/api/speaker", key(), R"({"on":true,"formats":["flac"]})", guest).status(), 204);
        QTRY_VERIFY(speaker(events).contains("totalFrames"));
        const auto chunk = [&] {
            return request("GET", "/api/sound/" + speaker(events).value("stream").toString().toLatin1()
                    + "?format=flac&from=48000", key(), { }, guest).body();
        };
        const auto pace = [&](const QByteArray& body) {
            return request("POST", "/api/speaker/pace", key(), body, guest).status();
        };
        QVERIFY(!remote().syncCheck());
        QVERIFY(!speaker(events).value("tellsPace").toBool());
        QVERIFY(remote().syncCheckHint().isEmpty());
        const auto plain = chunk();
        QVERIFY(plain.size() > 1000);
        QTest::qWait(300);
        QCOMPARE(microphone->starts, 0);
        QVERIFY(remote().microphoneUse().isEmpty());

        // An app off the screen, on Android: told of, and tried again soon.
        microphone->refusal = QStringLiteral("in_background");
        microphone->peak = 0.5F;
        remote().setSyncCheck(true);
        const auto firstHint = remote().syncCheckHint();
        QTRY_VERIFY(speaker(events).value("tellsPace").toBool());
        QVERIFY(!remote().syncCheckHint().isEmpty());
        const auto coded = chunk();
        QVERIFY(coded != plain);
        QCOMPARE(chunk(), coded);
        QCOMPARE(pace(R"({"stream":"a","run":1,"clock":[1,1000],"points":[[1.5,0],[1.75,12000]]})"), 204);
        QCOMPARE(pace(R"({"stream":"a","run":1,"clock":[1],"points":[]})"), 400);
        QCOMPARE(pace("nonsense"), 400);
        QCOMPARE(request("POST", "/api/speaker/pace", key(), "{}", "X-CloudMus-Client: speakerB\r\n").status(), 403);
        // It listens once all plays steadily, and lets go as soon as it doesn't.
        QTRY_VERIFY_WITH_TIMEOUT(remote().syncCheckHint() != firstHint, 16000);
        QVERIFY(remote().microphoneUse().isEmpty());
        microphone->refusal.clear();
        QTRY_COMPARE_WITH_TIMEOUT(microphone->starts, 1, 8000);
        QCOMPARE(remote().syncCheckHint(), firstHint);
        QCOMPARE(microphone->stops, 0);
        QCOMPARE(remote().microphoneUse(), QStringLiteral("listening"));
        QVERIFY(!remote().microphoneUseText().isEmpty());
        QTRY_VERIFY(remote().syncCheckLevel() > 0.5);
        playback.togglePause();
        QTRY_COMPARE(microphone->stops, 1);
        QTRY_VERIFY(remote().microphoneUse().isEmpty());
        QCOMPARE(remote().syncCheckLevel(), 0.0);

        // Nobody hears a code in the low notes alone.
        QCOMPARE(request("POST", "/api/speaker", key(), R"({"place":"subwoofer"})", guest).status(), 204);
        QTRY_VERIFY(!speaker(events).value("tellsPace").toBool());
        QCOMPARE(chunk(), plain);
        QCOMPARE(request("POST", "/api/speaker", key(), R"({"place":"stereo"})", guest).status(), 204);
        QTRY_VERIFY(speaker(events).value("tellsPace").toBool());
        remote().setSyncCheck(false);
        QTRY_VERIFY(!speaker(events).value("tellsPace").toBool());
        QCOMPARE(chunk(), plain);
        QVERIFY(remote().syncCheckHint().isEmpty());
    }

    void speakerFollowsPlaybackAndGaplessPromotion()
    {
        start();
        auto& playback = core_->playback();
        playback.setOutput("null", 0);
        playback.setVolume(0);
        playback.setEdges(40, 60);
        playback.setRepeatMode(Playback::RepeatMode::Off);
        const QByteArray guest = "X-CloudMus-Client: speakerA\r\n";
        Client events(remote().port(), "GET", "/api/events", key(), guest);
        QTRY_COMPARE(remote().clients(), 1);

        QTemporaryDir files;
        QVERIFY(files.isValid());
        QVector<Playback::QueueEntry> queue;
        for (int index = 0; index < 3; ++index) {
            const auto path = files.filePath(QStringLiteral("track-%1.wav").arg(index));
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            const auto sound = FakeUpstream::silence(12);
            QCOMPARE(file.write(sound), sound.size());
            auto track = privateTrack(index);
            track.durationMs = 12000;
            queue.append({ kSource, track, false, path });
        }

        const auto scratch = [] {
            return QDir(QDir::tempPath()).entryList({ "cloudmus-pcm-*" }, QDir::Dirs);
        };
        const auto initialScratch = scratch();
        const auto state = [&] { return speaker(events); };
        const auto stream = [&] { return state().value("stream").toString().toLatin1(); };
        const auto revision = [&] { return state().value("revision").toInteger(); };
        const auto isAudible = [&] { return state().contains("anchor"); };
        const auto getSound = [&](const QByteArray& handle, const QByteArray& query) {
            return request("GET", "/api/sound/" + handle + query, key(), { }, guest);
        };

        QSignalSpy prepared(&playback.audioPlayer(), &Playback::AudioPlayer::prepared);
        playback.loadQueue(queue, 0);
        QTRY_VERIFY(playback.isPlaying());
        QTRY_VERIFY(!prepared.isEmpty());
        QCOMPARE(scratch(), initialScratch);

        remote().setSpeakersAllowed(true);
        QCOMPARE(request("POST", "/api/speaker", key(), R"({"on":true})", guest).status(), 204);
        QTRY_VERIFY(isAudible() && !stream().isEmpty());
        const QByteArray first = stream();
        QTRY_COMPARE(state().value("totalFrames").toInteger(), 576000);
        const auto tail = getSound(first, "?from=575993&frames=20");
        QCOMPARE(tail.status(), 200);
        QVERIFY(tail.head().contains("Content-Type: application/octet-stream"));
        QCOMPARE(tail.body(), QByteArray(7 * 4, '\0'));
        QCOMPARE(getSound(first, "?from=576000&frames=1").body().size(), 0);
        QCOMPARE(getSound(first, "?from=0&frames=48001").status(), 400);
        const auto reference = [](const QJsonObject& state) {
            const auto anchor = state.value("anchor").toObject();
            return anchor.value("time").toDouble()
                - anchor.value("frame").toDouble() / (48 * anchor.value("rate").toDouble());
        };
        const auto firstSpeakerAfter = [&](qsizetype sent) {
            const QByteArray marker("event: speaker\ndata: ");
            const auto firstEvent = events.reply.raw.indexOf(marker, sent);
            if (firstEvent < 0)
                return QJsonObject();
            const auto firstData = firstEvent + marker.size();
            const auto end = events.reply.raw.indexOf("\n\n", firstData);
            return end < 0 ? QJsonObject()
                           : QJsonDocument::fromJson(events.reply.raw.mid(firstData, end - firstData)).object();
        };
        const auto stereo = reference(state());
        const auto stereoRevision = revision();
        const auto sent = events.reply.raw.size();
        QSignalSpy roster(&remote(), &ViewModel::RemoteControl::speakersChanged);
        remote().setSpeakerPlace({}, "rear");
        QTRY_VERIFY(firstSpeakerAfter(sent).contains("anchor"));
        const auto rear = firstSpeakerAfter(sent);
        QVERIFY(rear.value("revision").toInteger() > stereoRevision);
        QVERIFY(qAbs(reference(rear) - stereo + 15) < 2.0);

        QTRY_VERIFY(isAudible());
        const auto beforeOffset = state();
        const auto offsetSent = events.reply.raw.size();
        remote().setSpeakerOffset({}, -200);
        QTRY_VERIFY(firstSpeakerAfter(offsetSent).contains("anchor"));
        const auto corrected = firstSpeakerAfter(offsetSent);
        QVERIFY(corrected.value("revision").toInteger() > beforeOffset.value("revision").toInteger());
        QVERIFY(qAbs(reference(corrected) - reference(beforeOffset) - 200) < 2.0);
        QCOMPARE(roster.size(), 2);
        remote().setSpeakerPlace({}, "stereo");
        remote().setSpeakerOffset({}, 0);
        QCOMPARE(roster.size(), 4);
        QTRY_VERIFY(isAudible());
        const auto playing = revision();
        playback.togglePause();
        QVERIFY(isAudible());
        QTRY_VERIFY(revision() > playing && !isAudible());
        QCOMPARE(stream(), first);

        const auto paused = revision();
        playback.seek(4000);
        QTRY_VERIFY(revision() > paused);
        QVERIFY(!isAudible());
        playback.resumeCurrent();
        QTRY_VERIFY(isAudible());
        QVERIFY(state().value("anchor").toObject().value("frame").toDouble() > 3.5 * 48000);
        const auto beforeOutput = revision();
        playback.setOutput("null", 0);
        QTRY_VERIFY(revision() > beforeOutput && isAudible());
        QCOMPARE(stream(), first);
        const auto beforeManual = revision();
        playback.playAt(1);
        QTRY_VERIFY(isAudible() && stream() != first && !stream().isEmpty());
        QVERIFY(revision() > beforeManual);
        QCOMPARE(getSound(first, "?from=0&frames=1").status(), 200);

        const auto second = stream();
        QTRY_VERIFY(prepared.size() >= 2);
        const auto beforeSeek = revision();
        playback.seek(11000);
        QTRY_VERIFY(revision() > beforeSeek);
        QTRY_VERIFY(playback.currentIndex() == 2 && stream() != second && !stream().isEmpty() && isAudible());
        QVERIFY(state().value("anchor").toObject().value("frame").toDouble() < 2 * 48000);
        QCOMPARE(roster.size(), 4);
        const auto third = stream();
        playback.stop();
        QTRY_VERIFY(!isAudible() && stream().isEmpty());
        QCOMPARE(getSound(third, "?from=0&frames=1").status(), 200);
        QCOMPARE(request("POST", "/api/speaker", key(), R"({"on":false})", guest).status(), 204);
        QTRY_COMPARE(scratch(), initialScratch);
    }

    void preparedStreamBecomesCurrentWithoutLosingItsAnchor()
    {
        start();
        auto& playback = core_->playback();
        playback.setOutput("null", 0);
        playback.setVolume(0);
        playback.setEdges(0, 0);
        playback.setRepeatMode(Playback::RepeatMode::Off);
        const QByteArray guest = "X-CloudMus-Client: speakerA\r\n";
        Client events(remote().port(), "GET", "/api/events", key(), guest);
        QTRY_COMPARE(remote().clients(), 1);
        remote().setSpeakersAllowed(true);
        QCOMPARE(request("POST", "/api/speaker", key(), R"({"on":true})", guest).status(), 204);

        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVector<Playback::QueueEntry> queue;
        constexpr auto rate = Playback::PcmDecoder::sampleRate;
        constexpr int duration = 4;
        for (int index = 0; index < 2; ++index) {
            const auto path = directory.filePath(QStringLiteral("track-%1.wav").arg(index));
            const auto pcm = FakeUpstream::silence(duration, rate, 2);
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(pcm), pcm.size());
            auto track = privateTrack(index);
            track.durationMs = duration * 1000;
            queue.append({ kSource, track, false, path });
        }
        playback.loadQueue(queue, 0);
        const auto next = [&] { return speaker(events).value("next").toObject(); };
        const auto stream = [&] { return speaker(events).value("stream").toString(); };
        QTRY_COMPARE(next().value("totalFrames").toInt(), duration * rate);
        QTRY_VERIFY(speaker(events).contains("anchor"));
        const auto oldStream = stream();
        const auto removed = next().value("stream").toString();
        QVERIFY(playback.removeFromQueue(playback.queue().at(1).uid));
        QTRY_VERIFY(next().isEmpty());
        const auto sound = [&](const QString& handle, const QByteArray& query) {
            return request("GET", "/api/sound/" + handle.toLatin1() + query, key(), { }, guest);
        };
        QCOMPARE(sound(removed, "?from=0&frames=1").status(), 410);
        playback.insertQueueEntry(queue.at(1), 0);
        QTRY_COMPARE(next().value("totalFrames").toInt(), duration * rate);
        const auto following = next().value("stream").toString();
        QVERIFY(following != removed && following != oldStream);
        QCOMPARE(sound(following, "?from=0&frames=1").body(), QByteArray(4, char(0)));
        QCOMPARE(sound(following, "?from=0&format=flac").soundFrames(), rate / 2);

        const auto saved = speaker(events);
        const auto start = events.reply.raw.size();
        QTRY_COMPARE_WITH_TIMEOUT(stream(), following, 6500);
        const auto anchorOrigin = [](const QJsonObject& state) {
            const auto anchor = state.value("anchor").toObject();
            return anchor.value("time").toDouble()
                - anchor.value("frame").toDouble() / (rate / 1000.0 * anchor.value("rate").toDouble());
        };
        auto before = saved;
        QJsonObject after;
        const QByteArray marker = "event: speaker\ndata: ";
        const auto raw = events.reply.raw.sliced(start);
        for (auto index = raw.indexOf(marker); index >= 0; index = raw.indexOf(marker, index + marker.size())) {
            const auto first = index + marker.size();
            const auto end = raw.indexOf("\n\n", first);
            if (end < 0)
                break;
            const auto state = QJsonDocument::fromJson(raw.mid(first, end - first)).object();
            QVERIFY2(state.contains("anchor"), QJsonDocument(state).toJson(QJsonDocument::Compact).constData());
            if (state.value("stream").toString() == following) {
                after = state;
                break;
            }
            before = state;
        }
        QVERIFY(!after.isEmpty());
        QCOMPARE(after.value("revision"), before.value("revision"));
        const double oldRate = before.value("anchor").toObject().value("rate").toDouble();
        QVERIFY(qAbs(anchorOrigin(after) - anchorOrigin(before) - duration * 1000 / oldRate) < 2.0);
        QCOMPARE(sound(oldStream, "?from=0&frames=1").status(), 200);
        QCOMPARE(after.value("totalFrames").toInt(), duration * rate);

        // Compare the first track's extrapolated boundary with the player's
        // new timestamp after its queue has started reporting it.
        QTest::qWait(250);
        QVERIFY(playback.audioPlayer().outputHasBeenContinuous());
        const auto heard = playback.audioPlayer().audiblePosition();
        QVERIFY(heard);
        const double predicted = (WebRemote::steadyMilliseconds(heard->time) - anchorOrigin(after))
            * after.value("anchor").toObject().value("rate").toDouble() / 1000.0;
        const double difference = heard->positionSeconds - predicted;
        qInfo() << "null output border offset, ms" << 1000 * difference;
        QVERIFY(qAbs(difference) < 0.08);
        QCOMPARE(speaker(events).value("revision"), after.value("revision"));
    }

    void speakerSoundCanBeReadBeforeTheDownloadFinishes()
    {
        const auto oldNetwork = qgetenv("CLOUDMUS_FAKE_NETWORK");
        const auto restore = qScopeGuard([&] {
            if (oldNetwork.isNull())
                qunsetenv("CLOUDMUS_FAKE_NETWORK");
            else
                qputenv("CLOUDMUS_FAKE_NETWORK", oldNetwork);
        });
        qputenv("CLOUDMUS_FAKE_NETWORK", "1");
        Net::bypassProxyForLoopback();
        startSources();
        auto& playback = core_->playback();
        playback.setOutput("null", 0);
        playback.setVolume(0);
        playback.setStreamRouteProvider([](const QString&) { return QNetworkProxy(QNetworkProxy::NoProxy); });
        const QByteArray guest = "X-CloudMus-Client: speakerA\r\n";
        Client events(remote().port(), "GET", "/api/events", key(), guest);
        QTRY_COMPARE(remote().clients(), 1);
        remote().setSpeakersAllowed(true);
        QCOMPARE(request("POST", "/api/speaker", key(), R"({"on":true})", guest).status(), 204);

        FakeUpstream upstream;
        const QString path = QStringLiteral("/speaker.wav");
        upstream.bodies.insert(path, FakeUpstream::silence(30));
        upstream.held.insert(path);
        auto track = privateTrack(0);
        track.id = upstream.url(path);
        playback.loadQueue(kSource, { track }, 0);
        QTRY_VERIFY(!upstream.requests.isEmpty());
        QTRY_VERIFY(speaker(events).contains("stream"));
        const auto url = "/api/sound/" + speaker(events).value("stream").toString().toLatin1() + "?from=0&frames=100";
        const auto early = request("GET", url, key(), { }, guest);
        QCOMPARE(early.status(), 200);
        QVERIFY(early.body().isEmpty());
        QVERIFY(!speaker(events).contains("totalFrames"));
        for (const QByteArray& format : { QByteArray("opus"), QByteArray("flac") }) {
            const auto compressed = request("GET", url + "&format=" + format, key(), { }, guest);
            QCOMPARE(compressed.status(), 200);
            QCOMPARE(compressed.soundFrames(), 0);
            QVERIFY(compressed.body().isEmpty());
        }
        upstream.release(path);
        QTRY_COMPARE(speaker(events).value("totalFrames").toInteger(), 1440000);
        const auto decoded = request("GET", url, key(), { }, guest);
        QCOMPARE(decoded.status(), 200);
        QCOMPARE(decoded.body(), QByteArray(400, '\0'));
    }

    void queueEditsAndPrivacy()
    {
        startSources();
        Playlist playlist { };
        playlist.id = QStringLiteral("private-playlist-id");
        playlist.title = QStringLiteral("Recognizable Private Collection");
        playlist.kind = QStringLiteral("playlist");
        QVector<Playback::QueueEntry> entries;
        for (int i = 0; i < 230; ++i)
            entries.append({ kSource, privateTrack(i) });
        core_->activePlaylist().activate({ kSource, playlist }, entries, 1);
        QTRY_VERIFY(core_->playback().hasCurrentTrack());

        const Reply initial = get("/api/queue");
        QCOMPARE(initial.status(), 200);
        auto page = initial.object();
        QCOMPARE(page.value("total").toInt(), 230);
        QCOMPARE(page.value("current").toInt(), 1);
        QCOMPARE(page.value("entries").toArray().size(), 100);
        QCOMPARE(rowAt(page, 1).value("fixed").toBool(), true);
        const auto track = trackAt(page, 0);
        QCOMPARE(track.value("source").toString(), QStringLiteral("Fake Source"));
        const QByteArray albumHandle = track.value("album").toObject().value("id").toString().toLatin1();
        QVERIFY(!albumHandle.isEmpty());
        for (const QByteArray secret : { "private-playlist-id", "Recognizable Private Collection", "private-track-id",
                 "private-artist-id", "private-album-id", "location", "recognizable-private", "example.invalid",
                 "liked", "disliked", "webUrl" })
            QVERIFY2(!initial.body().contains(secret), secret.constData());
        const auto coverHandle = track.value("id").toString().toLatin1();
        QVERIFY(!coverHandle.isEmpty());
        QCOMPARE(get("/api/album/" + coverHandle).status(), 410);
        QCOMPARE(get("/api/artist/unknown").status(), 410);
        QCOMPARE(post("/api/queue/add", encoded({ { "track", QString::fromLatin1(albumHandle) }, { "where", "end" } }))
                     .status(),
            410);
        QCOMPARE(post("/api/queue/add", encoded({ { "track", QString::fromLatin1(coverHandle) }, { "where", "end" } }))
                     .status(),
            204);
        QCOMPARE(core_->playback().queue().size(), 231);
        QCOMPARE(core_->playback().queue().last().track.id, privateTrack(0).id);

        page = get("/api/queue?offset=12&limit=500").object();
        QCOMPARE(page.value("offset").toInt(), 12);
        QCOMPARE(page.value("entries").toArray().size(), 200);
        QCOMPARE(trackAt(page, 0).value("title").toString(), privateTrack(12).title);
        page = get("/api/queue?offset=500").object();
        QCOMPARE(page.value("offset").toInt(), 231);
        QVERIFY(page.value("entries").toArray().isEmpty());
        QCOMPARE(get("/api/queue?offset=-1").status(), 400);

        const qint64 first = rowAt(initial.object(), 0).value("uid").toInteger();
        const qint64 another = rowAt(initial.object(), 3).value("uid").toInteger();
        const qint64 fixed = rowAt(initial.object(), 1).value("uid").toInteger();
        QVERIFY(first > 0 && another > 0 && fixed > 0);
        QCOMPARE(post("/api/queue/remove", encoded({ { "uid", fixed } })).status(), 409);
        QCOMPARE(post("/api/queue/remove", encoded({ { "uid", first } })).status(), 204);
        QCOMPARE(post("/api/queue/play", encoded({ { "uid", first } })).status(), 409);
        QCOMPARE(post("/api/queue/remove", encoded({ { "uid", first } })).status(), 409);
        QCOMPARE(post("/api/queue/move", encoded({ { "uid", another }, { "before", first } })).status(), 409);
        QCOMPARE(post("/api/queue/move", encoded({ { "uid", another }, { "before", 0 } })).status(), 204);
        QCOMPARE(core_->playback().queue().last().uid, quint64(another));
        QCOMPARE(post("/api/player/shuffle", "{\"on\":true}").status(), 204);
        const auto order = core_->playback().playOrder();
        page = get("/api/queue?offset=0&limit=200").object();
        QCOMPARE(page.value("current").toInteger(), order.indexOf(core_->playback().playOrderHead()));
        QVERIFY(page.value("revision").toInteger() > initial.object().value("revision").toInteger());
        for (int i = 0; i < 200; ++i)
            QCOMPARE(rowAt(page, i).value("uid").toInteger(), qint64(core_->playback().queue()[order[i]].uid));
        const QJsonArray calls
            = await(core_->sourceManager().client(kSource)->callRaw(QStringLiteral("fake.received"), { }, 2000))
                  .value("calls")
                  .toArray();
        QVERIFY(calls.isEmpty());
    }

    void queueBeforeAnythingPlays()
    {
        {
            Config::Settings settings;
            settings.setLastActivePlaylist({ kSource, QStringLiteral("p1"), QStringLiteral("playlist") });
            settings.setLastActiveTrack(QStringLiteral("t2"), 1);
        }
        startSources();
        QTRY_COMPARE(core_->activePlaylist().entries().size(), 2);
        QVERIFY(!core_->playback().hasQueue());
        const auto page = get("/api/queue").object();
        QCOMPARE(page.value("total").toInt(), 2);
        QCOMPARE(page.value("current").toInt(), 1);
        QCOMPARE(page.value("editable"), QJsonValue(false));
        QVERIFY(!rowAt(page, 1).contains("uid"));
        QCOMPARE(post("/api/queue/play", "{\"index\":0}").status(), 204);
        QTRY_VERIFY(core_->playback().hasCurrentTrack());
        QCOMPARE(core_->playback().currentTrack().id, QStringLiteral("t1"));
        QCOMPARE(post("/api/queue/play", "{\"index\":1}").status(), 409);
    }

    void trackDetailsAndPlayNow()
    {
        const auto playing = privateTrack(0);
        auto cached = privateTrack(1);
        cached.id = QStringLiteral("private-track-id-remote-quality");
        const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
            + QStringLiteral("/cloudmus/tracks");
        const QString cacheKey = Playback::TrackCache::keyFor(kSource, cached.id);
        QString filePath;
        {
            Playback::TrackCache cache(cacheDir);
            QFile audio(cache.partPath(cacheKey));
            QVERIFY(audio.open(QIODevice::WriteOnly));
            const QByteArray wave = FakeUpstream::silence(30);
            QCOMPARE(audio.write(wave), wave.size());
            audio.close();
            filePath = cache.commit(cacheKey);
            QVERIFY(!filePath.isEmpty());
        }
        const auto clear = qScopeGuard([&] {
            stop();
            QFile::remove(filePath);
        });
        startSources();
        auto unknown = privateTrack(2);
        unknown.webUrl = QStringLiteral("file:///home/owner/another-private-file");
        core_->playback().loadQueue(
            { { kSource, playing, false, QUrl::fromLocalFile(filePath).toString() }, { kSource, cached },
                { kSource, unknown } },
            0);
        const auto queue = get("/api/queue").object();
        const QJsonObject row = trackAt(queue, 1);
        const QByteArray handle = row.value("id").toString().toLatin1();
        const QByteArray unknownHandle = trackAt(queue, 2).value("id").toString().toLatin1();
        const QByteArray albumHandle = row.value("album").toObject().value("id").toString().toLatin1();
        QVERIFY(!handle.isEmpty() && !unknownHandle.isEmpty() && !albumHandle.isEmpty());
        QCOMPARE(get("/api/track/" + albumHandle).status(), 410);
        QCOMPARE(get("/api/track/" + cached.id.toLatin1()).status(), 410);
        QCOMPARE(request("POST", "/api/track/" + handle, key(), "{}").status(), 405);

        auto& states = core_->trackStates();
        states.setLastPlayed(kSource, cached.id, QDateTime::currentDateTimeUtc());
        QSignalSpy wanted(&states, &Library::TrackStates::streamQualityWanted);
        Client waiting(remote().port(), "GET", "/api/track/" + handle, key());
        QTRY_VERIFY(!wanted.isEmpty());
        QCOMPARE(wanted.last().at(1).toString(), cached.id);
        QTRY_VERIFY(waiting.closed());
        QCOMPARE(waiting.reply.status(), 200);
        auto details = waiting.reply.object();
        QCOMPARE(details.take("quality"), QJsonValue("PCM_S16LE · 128 kbps"));
        QCOMPARE(details.take("webUrl"), QJsonValue(*cached.webUrl));
        QCOMPARE(details, row);
        QVERIFY(waiting.reply.head().contains("Cache-Control: no-store"));
        for (const QByteArray secret : { "private-track-id", "private-artist-id", "private-album-id", "location",
                 "recognizable-private", "liked", "disliked", "lastPlayed", "history" })
            QVERIFY2(!waiting.reply.body().contains(secret), secret.constData());

        const Reply noQuality = get("/api/track/" + unknownHandle);
        QCOMPARE(noQuality.status(), 200);
        QCOMPARE(noQuality.object(), trackAt(queue, 2));
        QVERIFY(!noQuality.body().contains("another-private-file"));

        const QByteArray clientHeader = "X-CloudMus-Client: guest_play_now\r\n";
        Client guest(remote().port(), "GET", "/api/events", key(), clientHeader);
        QTRY_COMPARE(remote().clients(), 1);
        QSignalSpy activity(&remote(), &ViewModel::RemoteControl::guestActivity);
        const auto add = [&](const QByteArray& trackHandle, const QString& where) {
            return request("POST", "/api/queue/add", key(),
                encoded({ { "track", QString::fromLatin1(trackHandle) }, { "where", where } }), clientHeader).status();
        };
        QCOMPARE(add(handle, QStringLiteral("later")), 400);
        QCOMPARE(add(albumHandle, QStringLiteral("now")), 410);
        QCOMPARE(add(handle, QStringLiteral("now")), 204);
        QTRY_COMPARE(core_->playback().currentTrack().id, cached.id);
        QCOMPARE(activity.size(), 1);
        QCOMPARE(activity.first().last().toString(), QStringLiteral("Playing: Song 1"));
    }

    void sourceIconUsesManifestAndContent()
    {
        const QString other = QStringLiteral("source_without_icon");
        installFakeBackendManifests({ { kSource, QStringLiteral("Fake") }, { other, QStringLiteral("Other") } });
        QTemporaryDir files;
        QVERIFY(files.isValid());
        QFile icon(files.filePath(QStringLiteral("source.png")));
        const QByteArray svg = "<?xml version='1.0'?><svg xmlns='http://www.w3.org/2000/svg' width='12' height='12'/>";
        QVERIFY(icon.open(QIODevice::WriteOnly));
        QCOMPARE(icon.write(svg), svg.size());
        icon.close();

        QFile manifest(Config::configHome() + QStringLiteral("/cloudmus/backends.d/fake.json"));
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        QJsonObject contents = QJsonDocument::fromJson(manifest.readAll()).object();
        manifest.close();
        contents.insert("icon", icon.fileName());
        QVERIFY(manifest.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(manifest.write(encoded(contents)) > 0);
        manifest.close();

        startSources(2);
        const Reply emptySearch = get("/api/search?q=");
        QCOMPARE(emptySearch.status(), 200);
        QVERIFY(emptySearch.object().value("tracks").toArray().isEmpty());
        QVERIFY(!emptySearch.body().contains(other.toLatin1()));
        QByteArray svgPath;
        QByteArray missingPath;
        for (const auto& entry : emptySearch.object().value("sources").toArray()) {
            const auto source = entry.toObject();
            const QByteArray path = "/api/source-icon/" + source.value("id").toString().toLatin1();
            if (source.value("name").toString() == QStringLiteral("Fake")) {
                QCOMPARE(source.value("hasIcon"), QJsonValue(true));
                svgPath = path;
            } else {
                QCOMPARE(source.value("hasIcon"), QJsonValue(false));
                missingPath = path;
            }
        }
        QVERIFY(!svgPath.isEmpty() && !missingPath.isEmpty());
        const Reply picture = get(svgPath);
        QCOMPARE(picture.status(), 200);
        QCOMPARE(picture.body(), svg);
        QVERIFY(picture.head().contains("Content-Type: image/svg+xml"));
        QVERIFY(picture.head().contains("Cache-Control: no-store"));
        QCOMPARE(get(missingPath).status(), 404);
        QCOMPARE(get("/api/source-icon/fake").status(), 410);
        QCOMPARE(get("/api/track/" + svgPath.mid(QByteArray("/api/source-icon/").size())).status(), 410);

        QImage image(12, 12, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QByteArray bytes;
        QBuffer buffer(&bytes);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(image.save(&buffer, "PNG"));
        QVERIFY(icon.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(icon.write("<html>Private file</html>") > 0);
        icon.close();
        QCOMPARE(get(svgPath).status(), 404);
        QVERIFY(icon.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(icon.write(bytes), bytes.size());
        icon.close();
        const Reply pngReply = get(svgPath);
        QCOMPARE(pngReply.status(), 200);
        QVERIFY(pngReply.head().contains("Content-Type: image/png"));
        QCOMPARE(pngReply.body(), bytes);
    }

    void albumSaysWhatThereIsToReadAboutIt()
    {
        startSources();
        const auto open = [this](const QString& id) {
            const auto found = get("/api/search?q=" + id.toLatin1()).object().value("albums").toArray().first().toObject();
            return get("/api/album/" + found.value("id").toString().toLatin1()).object();
        };
        const auto full = open(QStringLiteral("about-short"));
        QVERIFY(full.value("description").toString().endsWith(QStringLiteral("\n\nFrom Wikipedia")));
        // Only what a browser may open.
        const QJsonObject wikipedia { { "title", "Wikipedia" }, { "url", "https://example.invalid/wiki/Album" },
            { "kind", "wikipedia" } };
        QCOMPARE(full.value("links").toArray(), QJsonArray { wikipedia });
        QVERIFY(!open(QStringLiteral("about-text")).contains("links"));
        QVERIFY(!open(QStringLiteral("about-link")).contains("description"));
        const auto plain = open(QStringLiteral("album"));
        QVERIFY(!plain.isEmpty() && !plain.contains("description") && !plain.contains("links"));
    }

    void savedAlbumUsesExistingTrackCache()
    {
        const QString source = QStringLiteral("saved-remote");
        installFakeBackendManifests({ { source, QStringLiteral("Saved source") } });
        startSources();
        const auto& cache = core_->playlistTracks();
        cache.removeSource(source);
        const auto clear = qScopeGuard([&] { cache.removeSource(source); });
        const auto results = get("/api/search?q=album").object();
        const auto found = results.value("albums").toArray().first().toObject();
        const auto track = results.value("tracks").toArray().first().toObject();
        const QByteArray path = "/api/album/" + found.value("id").toString().toLatin1();
        QVERIFY(path != "/api/album/");
        const Reply missing = get(path + "?saved=1");
        QCOMPARE(missing.status(), 404);
        QCOMPARE(missing.object().value("error"), QJsonValue("not_found"));
        QCOMPARE(get("/api/album/" + track.value("id").toString().toLatin1() + "?saved=1").status(), 410);

        const auto calls = [&] {
            return await(core_->sourceManager().client(source)
                             ->callRaw(QStringLiteral("fake.catalogRequests"), { }, 2000))
                .value("calls").toArray();
        };
        const auto before = calls();
        const auto stored = privateTrack(0);
        cache.save(source, QStringLiteral("album-1"), { { source, stored } });
        const Reply saved = get(path + "?saved=1");
        QCOMPARE(saved.status(), 200);
        QVERIFY(saved.head().contains("Cache-Control: no-store"));
        QCOMPARE(saved.object().value("album"), QJsonValue(found));
        QCOMPARE(saved.object().value("saved"), QJsonValue(true));
        QCOMPARE(saved.object().value("more"), QJsonValue(false));
        const auto rows = saved.object().value("tracks").toArray();
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().toObject().value("title"), QJsonValue(stored.title));
        QVERIFY(!saved.body().contains("recognizable-private"));
        QVERIFY(!saved.body().contains("liked"));
        QCOMPARE(calls(), before);

        const Reply live = get(path);
        QCOMPARE(live.status(), 200);
        QVERIFY(!live.object().contains("saved"));
        QCOMPARE(live.object().value("tracks").toArray().size(), 2);
        QCOMPARE(calls().size(), before.size() + 1);
    }

    void coversUseHandlesAndWaitForTheCache()
    {
        Net::bypassProxyForLoopback();
        startSources();
        QTemporaryDir files;
        QVERIFY(files.isValid());
        QImage image(16, 16, QImage::Format_RGB32);
        image.fill(Qt::red);
        const QString localPath = files.filePath(QStringLiteral("picture.jpg"));
        QVERIFY(image.save(localPath, "PNG"));
        FakeUpstream upstream;
        const QString remotePath = QStringLiteral("/cover.png");
        QByteArray bytes;
        QBuffer buffer(&bytes);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(image.save(&buffer, "PNG"));
        upstream.bodies.insert(remotePath, bytes);
        upstream.held.insert(remotePath);

        auto cached = privateTrack(0);
        cached.coverUrl = QUrl::fromLocalFile(localPath).toString();
        auto fetching = privateTrack(1);
        fetching.album->coverUrl = upstream.url(remotePath);
        core_->playback().loadQueue({ { kSource, cached }, { kSource, fetching } }, 0);
        const auto queue = get("/api/queue").object();
        const auto cover
            = [&](int row) { return "/api/cover/" + trackAt(queue, row).value("cover").toString().toLatin1(); };
        const Reply local = get(cover(0));
        QCOMPARE(local.status(), 200);
        QVERIFY(local.head().contains("Content-Type: image/png"));
        QVERIFY(local.body().startsWith("\x89PNG\r\n\x1a\n"));
        QCOMPARE(get("/api/cover/unknown").status(), 410);

        Client waiting(remote().port(), "GET", cover(1) + "?size=large", key());
        QTRY_VERIFY(!upstream.requests.isEmpty());
        QVERIFY(!waiting.closed());
        QVERIFY(waiting.reply.raw.isEmpty());
        upstream.release(remotePath);
        QTRY_VERIFY(waiting.closed());
        QCOMPARE(waiting.reply.status(), 200);
        QVERIFY(waiting.reply.head().contains("Content-Type: image/jpeg"));
        QVERIFY(waiting.reply.body().startsWith("\xff\xd8\xff"));
    }

    void searchAndCatalogPages()
    {
        const QString second = QStringLiteral("second");
        const QString failed = QStringLiteral("failed");
        installFakeBackendManifests({ { kSource, QStringLiteral("Fake") }, { second, QStringLiteral("Second"), 100 },
            { failed, QStringLiteral("Failed"), 0, true } });
        startSources(3);
        const auto results = get("/api/search?q=duplicates").object();
        const auto tracks = results.value("tracks").toArray();
        QCOMPARE(tracks.size(), 6);
        const auto searchSources = core_->search().sources();
        QStringList enabled;
        for (const auto& source : searchSources) {
            if (source.id != failed)
                enabled.append(source.name);
        }
        for (int i = 0; i < tracks.size(); ++i)
            QCOMPARE(tracks[i].toObject().value("source").toString(), enabled.at(i % 2));
        QCOMPARE(results.value("failed").toArray(), QJsonArray { QStringLiteral("Failed") });
        const auto artists = results.value("artists").toArray();
        QCOMPARE(artists.size(), 4);
        const QByteArray artistHandle = artists.at(0).toObject().value("id").toString().toLatin1();
        const Reply artist = get("/api/artist/" + artistHandle);
        QCOMPARE(artist.status(), 200);
        QCOMPARE(artist.object().value("popular").toArray().size(), 2);
        QVERIFY(artist.object().value("facts").toString().contains(QStringLiteral("Norway")));
        const auto links = artist.object().value("links").toArray();
        const QJsonObject official { { "title", "https://example.invalid/artist" },
            { "url", "https://example.invalid/artist" }, { "kind", "official" } };
        QCOMPARE(links, QJsonArray { official });
        QVERIFY(!artist.object().contains("webUrl"));
        QVERIFY(!artist.body().contains("file:"));
        QVERIFY(!artist.body().contains("javascript:"));
        QVERIFY(!artist.body().contains("artist-1"));
        const QByteArray similarHandle = artist.object().value("similar").toArray().first()
                                             .toObject().value("id").toString().toLatin1();
        QCOMPARE(get("/api/artist/" + similarHandle).object().value("webUrl"), QJsonValue("https://example.invalid/page"));
        const auto albums = results.value("albums").toArray();
        QCOMPARE(albums.size(), 2);
        const QByteArray albumHandle = albums.at(0).toObject().value("id").toString().toLatin1();
        const Reply album = get("/api/album/" + albumHandle);
        QCOMPARE(album.status(), 200);
        QCOMPARE(album.object().value("tracks").toArray().size(), 2);
        QCOMPARE(album.object().value("more"), QJsonValue(false));
        QCOMPARE(album.object().value("album").toObject().value("title").toString(), QStringLiteral("The Album"));
        QVERIFY(!album.body().contains("changed-by-source"));
        QCOMPARE(get("/api/artist/" + albumHandle).status(), 410);

        const auto sourceRows = get("/api/search").object().value("sources").toArray();
        QCOMPARE(sourceRows.size(), 3);
        const QByteArray firstFilter = tracks.first().toObject().value("sourceId").toString().toLatin1();
        QCOMPARE(results.value("sources").toArray(), sourceRows);
        QCOMPARE(artists.first().toObject().value("sourceId").toString().toLatin1(), firstFilter);
        QCOMPARE(albums.first().toObject().value("sourceId").toString().toLatin1(), firstFilter);

        QByteArray secondFilter;
        for (const auto& source : sourceRows) {
            const auto row = source.toObject();
            if (row.value("name").toString() == QStringLiteral("Second"))
                secondFilter = row.value("id").toString().toLatin1();
        }
        QVERIFY(!secondFilter.isEmpty());
        QVERIFY(secondFilter != second.toLatin1());
        core_->search().setSourceEnabled(second, false);
        const auto before = core_->search().sources();
        QCOMPARE(core_->settings().disabledSearchSources(), QStringList { second });
        QCOMPARE(get("/api/search?q=rock").object().value("tracks").toArray().size(), 6);
        const auto filtered = get("/api/search?q=rock&source=" + secondFilter).object();
        QCOMPARE(filtered.value("tracks").toArray().size(), 3);
        for (const auto& row : filtered.value("tracks").toArray())
            QCOMPARE(row.toObject().value("sourceId").toString().toLatin1(), secondFilter);
        QCOMPARE(filtered.value("sources").toArray(), sourceRows);
        QCOMPARE(get("/api/search?q=rock&source=" + firstFilter + "&source=" + secondFilter)
                     .object().value("tracks").toArray().size(), 6);
        QCOMPARE(get("/api/search?q=rock&source=" + secondFilter + "&source=" + secondFilter)
                     .object().value("tracks").toArray().size(), 3);
        QCOMPARE(get("/api/search?q=rock&source=" + second.toLatin1()).status(), 410);
        QCOMPARE(get("/api/search?source=" + artistHandle).status(), 410);
        QCOMPARE(core_->search().sources(), before);
        QCOMPARE(core_->settings().disabledSearchSources(), QStringList { second });

        Playlist preferred { };
        preferred.id = QStringLiteral("preferred-list");
        preferred.kind = QStringLiteral("playlist");
        core_->activePlaylist().activate({ second, preferred }, { { second, privateTrack(0) } }, 0);
        const auto preferredTracks = get("/api/search?q=rock").object().value("tracks").toArray();
        QCOMPARE(preferredTracks.size(), 6);
        QCOMPARE(preferredTracks.first().toObject().value("sourceId").toString().toLatin1(), secondFilter);

        auto entry = privateTrack(0);
        entry.artists = { { QStringLiteral("retry"), QStringLiteral("Retry") } };
        core_->playback().loadQueue({ { kSource, entry } }, 0);
        const QByteArray retry = trackAt(get("/api/queue").object(), 0)
                                     .value("artists")
                                     .toArray()
                                     .at(0)
                                     .toObject()
                                     .value("id")
                                     .toString()
                                     .toLatin1();
        QVERIFY(!retry.isEmpty());
        const Reply failure = get("/api/artist/" + retry);
        QCOMPARE(failure.status(), 502);
        QCOMPARE(failure.object(), QJsonObject({ { "error", "source" } }));
    }

    void corsAndLanguages()
    {
        start();
        const QByteArray own = "http://127.0.0.1:" + QByteArray::number(remote().port());
        const QByteArray origin = "Origin: " + own + "\r\n";
        const auto hello = request("GET", "/api/hello", key(), { }, origin);
        QCOMPARE(hello.status(), 200);
        QCOMPARE(hello.object().value("name").toString(), QStringLiteral("CloudMus"));
        QVERIFY(hello.head().contains("Vary: Origin"));
        QVERIFY(hello.head().contains("Access-Control-Allow-Origin: " + own));
        const QByteArray preflight = "Access-Control-Request-Method: GET\r\n"
                                     "Access-Control-Request-Headers: authorization\r\n"
                                     "Access-Control-Request-Private-Network: true\r\n";
        const auto options = request("OPTIONS", "/api/hello", { }, { }, origin + preflight);
        QCOMPARE(options.status(), 204);
        QVERIFY(options.head().contains("Access-Control-Allow-Origin: " + own));
        QVERIFY(options.head().contains("Access-Control-Allow-Headers: Authorization"));
        QVERIFY(options.head().contains("Access-Control-Allow-Private-Network: true"));
        const QByteArray foreign = "Origin: http://foreign.example\r\n";
        QVERIFY(!request("OPTIONS", "/api/hello", { }, { }, foreign + preflight).head().contains("Access-Control-"));
        QVERIFY(!request("GET", "/api/hello", key(), { }, foreign).head().contains("Access-Control-"));
        QVERIFY(!request("GET", "/api/queue", key(), { }, origin).head().contains("Access-Control-"));
        QCOMPARE(request("GET", "/api/texts", { }, { }, "Accept-Language: ru-RU,ru;q=0.9\r\n")
                     .object()
                     .value("language")
                     .toString(),
            QStringLiteral("ru"));
        QCOMPARE(
            request("GET", "/api/texts", { }, { }, "Accept-Language: xx-XX\r\n").object().value("language").toString(),
            QStringLiteral("en"));
    }

    void controlSettingsAndShownLink()
    {
        core_ = std::make_unique<App::Core>();
        QVERIFY(!remote().enabled());
        QVERIFY(!remote().running());
        QCOMPARE(remote().port(), 0);
        QCOMPARE(remote().shownIndex(), -1);
        QVERIFY(remote().links().isEmpty());
        QVERIFY(key().isEmpty());

        QStringList hosts { QStringLiteral("192.168.42.1"), QStringLiteral("127.0.0.1") };
        remote().setAddressProvider([&] { return hosts; });
        QTcpServer occupied;
        QVERIFY(occupied.listen(QHostAddress::AnyIPv4, 0));
        core_->settings().setWebRemotePort(occupied.serverPort());
        remote().setEnabled(true);
        QVERIFY(remote().enabled());
        QVERIFY2(remote().running(), qPrintable(remote().error()));
        QVERIFY(remote().port() != occupied.serverPort());
        QCOMPARE(remote().port(), core_->settings().webRemotePort());
        QVERIFY(!key().isEmpty());

        QCOMPARE(remote().shownIndex(), 0);
        const QString original = remote().links().first();
        QCOMPARE(remote().shownLink(), original);
        QVERIFY(original.startsWith(QStringLiteral("http://192.168.42.1:")));
        QCOMPARE(get("/api/hello").status(), 200);
        QCOMPARE(core_->settings().webRemoteHost(), QStringLiteral("127.0.0.1"));
        QVERIFY(remote().links().first().startsWith(QStringLiteral("http://127.0.0.1:")));
        QCOMPARE(remote().shownIndex(), 1);
        QCOMPARE(remote().shownLink(), original);
        remote().showNextLink();
        QCOMPARE(remote().shownIndex(), 0);
        QCOMPARE(remote().shownLink(), remote().links().first());
        remote().showNextLink();
        QCOMPARE(remote().shownLink(), original);
        remote().newCode();
        QCOMPARE(remote().shownIndex(), 1);
        QVERIFY(remote().shownLink() != original);
        QCOMPARE(QUrl(remote().shownLink()).host(), QUrl(original).host());
        hosts.removeFirst();
        remote().refreshAddresses();
        QCOMPARE(remote().shownIndex(), 0);
        QCOMPARE(QUrl(remote().shownLink()).host(), QStringLiteral("127.0.0.1"));
        const int savedPort = remote().port();
        core_.reset();
        core_ = std::make_unique<App::Core>();
        QVERIFY(remote().running());
        QCOMPARE(remote().port(), savedPort);
        remote().setEnabled(false);
        QVERIFY(!remote().enabled());
        QVERIFY(!remote().running());
        QCOMPARE(remote().clients(), 0);
        QCOMPARE(remote().port(), 0);
        QCOMPARE(remote().shownIndex(), -1);
        QVERIFY(remote().shownLink().isEmpty());
        QVERIFY(remote().links().isEmpty());
        QCOMPARE(core_->settings().webRemotePort(), savedPort);
    }

    void reportsListenFailureAndCanRetry()
    {
#ifdef Q_OS_LINUX
        core_ = std::make_unique<App::Core>();
        QTcpServer occupied;
        QVERIFY(occupied.listen(QHostAddress::AnyIPv4, 0));
        core_->settings().setWebRemotePort(occupied.serverPort());
        // Occupying one port still leaves the OS free to choose another.
        // Exhaust this process's descriptors so the fallback cannot open either.
        rlimit previous { };
        QCOMPARE(getrlimit(RLIMIT_NOFILE, &previous), 0);
        const rlimit limited { qMin(rlim_t(128), previous.rlim_cur), previous.rlim_max };
        QCOMPARE(setrlimit(RLIMIT_NOFILE, &limited), 0);
        QList<int> files;
        for (int fd = open("/dev/null", O_RDONLY | O_CLOEXEC); fd >= 0; fd = open("/dev/null", O_RDONLY | O_CLOEXEC))
            files.append(fd);
        remote().setEnabled(true);
        for (int fd : std::as_const(files))
            close(fd);
        QCOMPARE(setrlimit(RLIMIT_NOFILE, &previous), 0);
        QVERIFY(remote().enabled());
        QVERIFY(!remote().running());
        QVERIFY(!remote().error().isEmpty());
        QVERIFY(remote().links().isEmpty());
        remote().setEnabled(true);
        QVERIFY(remote().running());
        QVERIFY(remote().error().isEmpty());
#else
        QSKIP("Descriptor exhaustion in this test uses Linux resource limits");
#endif
    }

    void pageAndCatalogHaveTheSameEnglishTexts()
    {
        QFile script(QFINDTESTDATA("../resources/web/app.js"));
        QVERIFY(script.open(QIODevice::ReadOnly));
        const QString contents = QString::fromUtf8(script.readAll());
        const QRegularExpression call(QStringLiteral("\\bt\\(\"((?:[^\"\\\\]|\\\\.)*)\"\\s*[,)]"));
        QSet<QString> used;
        auto matches = call.globalMatch(contents);
        while (matches.hasNext()) {
            const auto match = matches.next();
            const QByteArray literal = "[\"" + match.captured(1).toUtf8() + "\"]";
            used.insert(QJsonDocument::fromJson(literal).array().at(0).toString());
        }
        const auto catalog = WebRemote::pageTexts();
        QCOMPARE(used, QSet<QString>(catalog.cbegin(), catalog.cend()));
    }

    void guestsTrackAnimalsActivityDisconnectAndBlock()
    {
        start();
        core_->playback().loadQueue({ { kSource, privateTrack(0) }, { kSource, privateTrack(1) } }, 0);

        const QJsonObject hello = get("/api/hello").object();
        QCOMPARE(hello.value("animals").toArray().size(), WebRemote::animalEmojis().size());

        const QByteArray clientA = "clientA_12345678";
        const QByteArray headerA = "X-CloudMus-Client: " + clientA + "\r\n";
        const QByteArray fox = QUrl::toPercentEncoding(QStringLiteral("🦊"));
        const QByteArray panda = QUrl::toPercentEncoding(QStringLiteral("🐼"));

        // Two tabs with the same clientId merge into one guest.
        Client tab1(remote().port(), "GET", "/api/events?animal=" + fox + "&manual=1", key(), headerA);
        QTRY_COMPARE(remote().clients(), 1);
        QCOMPARE(remote().connectedGuests().size(), 1);
        QCOMPARE(remote().connectedGuests().first().toMap().value("id").toString(), QString::fromLatin1(clientA));
        QCOMPARE(remote().connectedGuests().first().toMap().value("emoji").toString(), QStringLiteral("🦊"));

        Client tab2(remote().port(), "GET", "/api/events?animal=" + fox, key(), headerA);
        QTRY_VERIFY(tab2.reply.body().contains("event: player\n"));
        QCOMPARE(remote().clients(), 1);

        // Changing animal via POST /api/guest updates the guest immediately.
        QCOMPARE(request("POST", "/api/guest", key(), "{\"animal\":\"🐼\"}", headerA).status(), 204);
        QCOMPARE(remote().connectedGuests().first().toMap().value("emoji").toString(), QStringLiteral("🐼"));
        QCOMPARE(request("POST", "/api/guest", key(), "{\"animal\":\"invalid\"}", headerA).status(), 400);

        // Actions emit guestActivity with client id, current emoji, and description.
        QString lastId;
        QString lastEmoji;
        QString lastText;
        connect(&remote(), &ViewModel::RemoteControl::guestActivity, this,
            [&](const QString& id, const QString& emoji, const QString& text) {
                lastId = id;
                lastEmoji = emoji;
                lastText = text;
            });
        QCOMPARE(request("POST", "/api/player/volume", key(), "{\"volume\":55}", headerA).status(), 204);
        QCOMPARE(lastId, QString::fromLatin1(clientA));
        QCOMPARE(lastEmoji, QStringLiteral("🐼"));
        QCOMPARE(lastText, QStringLiteral("Volume 55%"));

        const quint64 secondUid = core_->playback().queue().at(1).uid;
        QCOMPARE(request("POST", "/api/queue/remove", key(),
                     encoded({ { "uid", qint64(secondUid) } }), headerA)
                     .status(),
            204);
        QCOMPARE(lastText, QStringLiteral("Removed: Song 1"));

        // Disconnect kicks both tabs, rejects automatic reconnect, allows manual=1.
        remote().disconnectGuest(QString::fromLatin1(clientA));
        QCOMPARE(remote().clients(), 0);
        QTRY_VERIFY(tab1.closed() && tab2.closed());
        QVERIFY(tab1.reply.body().contains("event: kicked\ndata: {\"reason\":\"disconnected\"}"));
        const Reply autoRetry = request("GET", "/api/events?animal=" + panda, key(), { }, headerA);
        QCOMPARE(autoRetry.status(), 403);
        QCOMPARE(autoRetry.object().value("error").toString(), QStringLiteral("disconnected"));

        Client rejoined(remote().port(), "GET", "/api/events?animal=" + panda + "&manual=1", key(), headerA);
        QTRY_COMPARE(remote().clients(), 1);

        // Block kicks client, persists across newCode() and restart, and rejects requests with 403 blocked.
        remote().blockGuest(QString::fromLatin1(clientA));
        QCOMPARE(remote().clients(), 0);
        QCOMPARE(remote().blockedGuests().size(), 1);
        const QString blockId = remote().blockedGuests().first().toMap().value("id").toString();
        QCOMPARE(remote().blockedGuests().first().toMap().value("emoji").toString(), QStringLiteral("🐼"));
        QTRY_VERIFY(rejoined.closed());
        QVERIFY(rejoined.reply.body().contains("event: kicked\ndata: {\"reason\":\"blocked\"}"));

        const Reply blockedManual = request("GET", "/api/events?animal=" + panda + "&manual=1", key(), { }, headerA);
        QCOMPARE(blockedManual.status(), 403);
        QCOMPARE(blockedManual.object().value("error").toString(), QStringLiteral("blocked"));

        // New code keeps blocked clients blocked; another client on loopback still connects.
        remote().newCode();
        QCOMPARE(remote().blockedGuests().size(), 1);
        QCOMPARE(request("GET", "/api/hello", key(), { }, headerA).status(), 403);
        const QByteArray clientB = "clientB_87654321";
        QCOMPARE(request("GET", "/api/hello", key(), { }, "X-CloudMus-Client: " + clientB + "\r\n").status(), 200);

        // Persists across Core restart.
        core_.reset();
        core_ = std::make_unique<App::Core>();
        QVERIFY(remote().running());
        QCOMPARE(remote().blockedGuests().size(), 1);
        QCOMPARE(request("GET", "/api/hello", key(), { }, headerA).status(), 403);

        // Unblock restores access immediately.
        remote().unblockGuest(blockId);
        QVERIFY(remote().blockedGuests().isEmpty());
        QCOMPARE(request("GET", "/api/hello", key(), { }, headerA).status(), 200);
    }

private:
    static void decodeSound(const QString& directory, const WebRemote::SoundFormatInfo& codec, const QByteArray& bytes,
        qint64 frames, QByteArray* decoded)
    {
        const auto path = QDir(directory).filePath(QStringLiteral("encoded.") + codec.name);
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), bytes.size());
        file.close();
        Playback::PcmDecoder decoder(directory);
        QSignalSpy failed(&decoder, &Playback::PcmDecoder::failed);
        decoder.decodeFile(path);
        QTRY_VERIFY(decoder.totalFrames() || !failed.isEmpty());
        QVERIFY2(failed.isEmpty(), qPrintable(failed.isEmpty() ? QString() : failed.first().first().toString()));
        QCOMPARE(decoder.totalFrames(), std::optional<qint64>(frames));
        *decoded = decoder.readFrames(0, frames);
    }

    void start()
    {
        core_ = std::make_unique<App::Core>();
        remote().setAddressProvider(
            [] { return QStringList { QStringLiteral("127.0.0.1"), QStringLiteral("192.168.42.1") }; });
        remote().setEnabled(true);
        QVERIFY2(remote().running(), qPrintable(remote().error()));
    }

    void startSources(int count = 1)
    {
        start();
        core_->sourceManager().startAll();
        QTRY_COMPARE(core_->search().sources().size(), count);
    }

    void stop()
    {
        if (!core_)
            return;
        for (auto* client : core_->sourceManager().clients())
            await(client->shutdown());
        core_.reset();
    }

    Reply request(const QByteArray& method, const QByteArray& path, const QByteArray& bearer = { },
        const QByteArray& body = { }, const QByteArray& headers = { }) const
    {
        Client client(remote().port(), method, path, bearer, headers, body);
        if (!QTest::qWaitFor([&] { return client.closed(); }, 5000))
            qWarning("HTTP request timed out: %s", path.constData());
        client.reply.raw += client.socket.readAll();
        return client.reply;
    }

    Reply get(const QByteArray& path) const { return request("GET", path, key()); }
    Reply post(const QByteArray& path, const QByteArray& body) const { return request("POST", path, key(), body); }
    QJsonObject speaker(const Client& events) const
    {
        const QByteArray marker = "event: speaker\ndata: ";
        const auto start = events.reply.raw.lastIndexOf(marker);
        if (start < 0)
            return { };
        const auto from = start + marker.size();
        const auto end = events.reply.raw.indexOf("\n\n", from);
        return end < 0 ? QJsonObject() : QJsonDocument::fromJson(events.reply.raw.mid(from, end - from)).object();
    }

    QByteArray key() const { return core_->settings().webRemoteKey().toLatin1(); }
    ViewModel::RemoteControl& remote() const { return core_->remoteControl(); }

    // A guest and a player in a room, with the player's track paused near its
    // end, and a microphone that hears what hear() says.
    struct CalibrationRoom {
        static constexpr int rate = 48000;
        static constexpr double guestDelay = 0.087375;
        static constexpr double guestStrength = 0.023;
        static constexpr double playerOffset = -29.5;
        static constexpr double guestStartOffset = 91.75;
        static constexpr double foundOffset = playerOffset - guestDelay * 1000;

        explicit CalibrationRoom(WebRemoteApiTest& testing)
            : test(testing)
        {
            auto capture = std::make_unique<FakeCalibrationCapture>();
            microphone = capture.get();
            test.remote().setCalibrationCapture(std::move(capture));
        }

        void furnish()
        {
            auto& remote = test.remote();
            remote.setMicrophone("synthetic");
            test.core_->nowPlaying().setQuiet(false);
            test.core_->nowPlaying().setVolume(40);
            remote.setSpeakerVolume({}, 26);
            auto& playback = test.core_->playback();
            playback.setOutput("null", 0);
            playback.setEdges(0, 0);
            playback.setRepeatMode(Playback::RepeatMode::Off);
            remote.setSpeakersAllowed(true);
            remote.setSpeakerPlace({}, "front");
            remote.setSpeakerOffset({}, playerOffset);
            events = std::make_unique<Client>(remote.port(), "GET", "/api/events", test.key(), guest);
            QTRY_COMPARE(remote.clients(), 1);
            QCOMPARE(test.request("POST", "/api/speaker", test.key(),
                             R"({"on":true,"place":"rear","offsetMs":91.75,"volume":0})", guest).status(),
                204);
        }

        void loadTracks()
        {
            QVERIFY(directory.isValid());
            const auto path = directory.filePath("calibration.wav");
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            const auto wav = FakeUpstream::silence(50, rate, 2);
            QCOMPARE(file.write(wav), wav.size());
            file.close();
            auto first = privateTrack(0);
            auto second = privateTrack(1);
            first.durationMs = second.durationMs = 50000;
            auto& playback = test.core_->playback();
            playback.loadQueue({ { kSource, first, false, path }, { kSource, second, false, path } }, 0);
            QTRY_VERIFY(playback.isPlaying());
            playback.togglePause();
            playback.seek(47000);
            QTRY_VERIFY(playback.audioPlayer().calibrationPosition());
            QTRY_VERIFY(speaker().contains("totalFrames"));
        }

        QJsonObject speaker() { return test.speaker(*events); }
        QByteArray stream() { return speaker().value("stream").toString().toLatin1(); }
        double guestGain() { return speaker().value("recipe").toObject().value("left").toArray().first().toDouble(); }
        double guestOffset() { return speaker().value("offsetMs").toDouble(); }

        Reply sound(const QByteArray& handle, qint64 from, int frames)
        {
            return test.request("GET", "/api/sound/" + handle + "?from=" + QByteArray::number(from)
                    + "&frames=" + QByteArray::number(frames), test.key(), {}, guest);
        }

        // From now on the room is like that, as if it had always been.
        void hear(const QByteArray& streamHandle, double oldOffset, int playerVolume, double correction, double gain)
        {
            const WebRemote::CalibrationSignal signal(QList<WebRemote::CalibrationSignal::Speaker>(2));
            constexpr double inputLatency = 0.12;
            constexpr int period = WebRemote::CalibrationCode::periodFrames;
            constexpr int from = 10 * rate;
            QByteArray guestSound;
            while (guestSound.size() < period * 4) {
                const auto response = sound(streamHandle, from + guestSound.size() / 4, rate / 2);
                QCOMPARE(response.status(), 200);
                QCOMPARE(response.body().size(), rate / 2 * 4);
                guestSound += response.body();
            }
            std::vector<double> own(period);
            for (int frame = 0; frame < period; ++frame)
                own[frame] = WebRemote::speakerVolumeGain(playerVolume) * signal.value(0, double(from + frame) / rate);
            const auto ownLate = qRound64(inputLatency * rate);
            const auto guestLate = qRound64(
                (inputLatency + guestDelay + (correction - playerOffset + oldOffset) / 1000) * rate);
            auto& samples = microphone->recording.samples;
            for (qint64 sample = 0; sample < qint64(samples.size()); ++sample) {
                const auto guestFrame = (sample - guestLate + 100 * period) % period;
                samples[sample] = float(own[(sample - ownLate + 100 * period) % period]
                    + gain * guestStrength * qFromLittleEndian<qint16>(guestSound.constData() + guestFrame * 4) / 32768.0);
            }
        }

        WebRemoteApiTest& test;
        FakeCalibrationCapture* microphone;
        QTemporaryDir directory;
        const QByteArray guest = "X-CloudMus-Client: speakerA\r\n";
        std::unique_ptr<Client> events;
    };

    std::unique_ptr<App::Core> core_;
    QString configPath_;
    QVariantMap oldSettings_;
    QString snapshotPath_;
    QByteArray oldSnapshot_;
};

QObject* makeWebRemoteApiTest() { return new WebRemoteApiTest; }

} // namespace Tests

#include "WebRemoteApiTest.moc"
