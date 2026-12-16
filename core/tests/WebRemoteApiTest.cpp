#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkProxy>
#include <QRegularExpression>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

#ifdef Q_OS_LINUX
#include <fcntl.h>
#include <sys/resource.h>
#include <unistd.h>
#endif

#include "Core.h"
#include "FakeBackend.h"
#include "FakeUpstream.h"
#include "Guests.h"
#include "ProxyRouting.h"
#include "TestSupport.h"
#include "Texts.h"

namespace Tests {
namespace {

const QString kSource = QStringLiteral("fake");

struct Reply {
    QByteArray raw;

    int status() const { return raw.mid(9, 3).toInt(); }
    QByteArray head() const { return raw.left(raw.indexOf("\r\n\r\n")); }
    QByteArray body() const { return raw.mid(raw.indexOf("\r\n\r\n") + 4); }
    QJsonObject object() const { return QJsonDocument::fromJson(body()).object(); }
};

class Client : public QObject {
public:
    Client(int port, const QByteArray& method, const QByteArray& target, const QByteArray& key,
        const QByteArray& headers = { }, const QByteArray& body = { })
    {
        QByteArray request = method + ' ' + target + " HTTP/1.1\r\nHost: localhost\r\n" + headers;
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
            "/fonts/Manrope-Regular.ttf",
            "/fonts/Manrope-SemiBold.ttf",
            "/fonts/Manrope-Bold.ttf",
            "/icons/logo.svg",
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
            "/icons/repeat.svg",
            "/icons/repeat_one.svg",
            "/icons/search.svg",
            "/icons/shuffle.svg",
            "/icons/skip_next.svg",
            "/icons/skip_previous.svg",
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
        QTRY_VERIFY(events.reply.body().contains("\"volume\":40"));
        int level = 21;
        remote().setVolumeControl({ [&] { return level; },
            [&](int volume) {
                level = volume;
                remote().systemVolumeChanged();
            } });
        QTRY_VERIFY(events.reply.body().contains("\"volume\":21"));
        QCOMPARE(post("/api/player/volume", "{\"volume\":33}").status(), 204);
        QCOMPARE(level, 33);
        QTRY_VERIFY(events.reply.body().contains("\"volume\":33"));
        const qsizetype sent = events.reply.body().size();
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
        QVERIFY(!artist.body().contains("example.invalid"));
        QVERIFY(!artist.body().contains("artist-1"));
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

        core_->search().setSourceEnabled(second, false);
        QCOMPARE(get("/api/search?q=rock").object().value("tracks").toArray().size(), 3);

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
    QByteArray key() const { return core_->settings().webRemoteKey().toLatin1(); }
    ViewModel::RemoteControl& remote() const { return core_->remoteControl(); }

    std::unique_ptr<App::Core> core_;
    QString configPath_;
    QVariantMap oldSettings_;
    QString snapshotPath_;
    QByteArray oldSnapshot_;
};

QObject* makeWebRemoteApiTest() { return new WebRemoteApiTest; }

} // namespace Tests

#include "WebRemoteApiTest.moc"
