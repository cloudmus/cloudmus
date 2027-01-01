#include "FakeBackend.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>
#include <QThreadPool>
#include <QUrl>

#include "Paths.h"

#include <cstdio>
#include <iostream>
#include <mutex>
#include <string>

#include <utility>

namespace Tests {

namespace {

// How long the front waits for playback.play (PlaybackController).
constexpr unsigned long kPlayTimeoutMs = 5000;

void send(const QJsonObject& message)
{
    const QByteArray line = QJsonDocument(message).toJson(QJsonDocument::Compact);
    static std::mutex outputMutex;
    const std::lock_guard lock(outputMutex);
    std::fwrite(line.constData(), 1, size_t(line.size()), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

void reply(const QJsonValue& id, const QJsonObject& result)
{
    send({ { QStringLiteral("jsonrpc"), QStringLiteral("2.0") }, { QStringLiteral("id"), id },
        { QStringLiteral("result"), result } });
}

// Switched by a test, while it runs: no network as long as this file exists.
bool networkIsDown()
{
    const QString file = qEnvironmentVariable("CLOUDMUS_FAKE_OFFLINE_FILE");
    return !file.isEmpty() && QFile::exists(file);
}

void replyOffline(const QJsonValue& id)
{
    send({ { QStringLiteral("jsonrpc"), QStringLiteral("2.0") }, { QStringLiteral("id"), id },
        { QStringLiteral("error"),
            QJsonObject { { QStringLiteral("code"), 1200 }, { QStringLiteral("message"), QStringLiteral("no network") },
                { QStringLiteral("data"),
                    QJsonObject { { QStringLiteral("reason"), QStringLiteral("offline") } } } } } });
}

void replyError(const QJsonValue& id, int code, const QString& message)
{
    send({ { QStringLiteral("jsonrpc"), QStringLiteral("2.0") }, { QStringLiteral("id"), id },
        { QStringLiteral("error"),
            QJsonObject { { QStringLiteral("code"), code }, { QStringLiteral("message"), message } } } });
}

// What a source says of a track it refuses to this connection
// (docs/protocol.md §9.1): ids starting with "blocked".
const QString kBlockedMessage = QStringLiteral("verify that you're human");
QJsonObject blockedData(const QString& trackId)
{
    return { { QStringLiteral("retryable"), false }, { QStringLiteral("trackId"), trackId },
        { QStringLiteral("reason"), QStringLiteral("blocked") } };
}

void notify(const QString& method, const QJsonObject& params)
{
    send({ { QStringLiteral("jsonrpc"), QStringLiteral("2.0") }, { QStringLiteral("method"), method },
        { QStringLiteral("params"), params } });
}

QJsonObject settingsDescription(const QJsonObject& values)
{
    const auto value = [&](const char* key, const QJsonValue& fallback) {
        return values.contains(QLatin1String(key)) ? values.value(QLatin1String(key)) : fallback;
    };
    return {
        { QStringLiteral("groups"),
            QJsonArray { QJsonObject { { QStringLiteral("id"), QStringLiteral("more") },
                { QStringLiteral("title"), QStringLiteral("More") },
                { QStringLiteral("description"), QStringLiteral("More of them") } } } },
        { QStringLiteral("fields"),
            QJsonArray {
                QJsonObject { { QStringLiteral("key"), QStringLiteral("quality") },
                    { QStringLiteral("label"), QStringLiteral("Quality") },
                    { QStringLiteral("type"), QStringLiteral("enum") },
                    { QStringLiteral("default"), QStringLiteral("high") },
                    { QStringLiteral("value"), value("quality", QStringLiteral("high")) },
                    { QStringLiteral("options"),
                        QJsonArray { QJsonObject { { QStringLiteral("value"), QStringLiteral("high") },
                                         { QStringLiteral("label"), QStringLiteral("High") } },
                            QJsonObject { { QStringLiteral("value"), QStringLiteral("low") },
                                { QStringLiteral("label"), QStringLiteral("Low") } } } } },
                QJsonObject { { QStringLiteral("key"), QStringLiteral("count") },
                    { QStringLiteral("group"), QStringLiteral("more") },
                    { QStringLiteral("label"), QStringLiteral("Count") },
                    { QStringLiteral("type"), QStringLiteral("integer") }, { QStringLiteral("default"), 3 },
                    { QStringLiteral("value"), value("count", 3) }, { QStringLiteral("min"), 1 },
                    { QStringLiteral("max"), 9 } },
                QJsonObject { { QStringLiteral("key"), QStringLiteral("flag") },
                    { QStringLiteral("group"), QStringLiteral("more") },
                    { QStringLiteral("label"), QStringLiteral("Flag") },
                    { QStringLiteral("description"), QStringLiteral("Takes a restart") },
                    { QStringLiteral("type"), QStringLiteral("boolean") }, { QStringLiteral("default"), false },
                    { QStringLiteral("value"), value("flag", false) }, { QStringLiteral("restartRequired"), true } },
                QJsonObject { { QStringLiteral("key"), QStringLiteral("name") },
                    { QStringLiteral("group"), QStringLiteral("more") },
                    { QStringLiteral("label"), QStringLiteral("Name") },
                    { QStringLiteral("type"), QStringLiteral("string") }, { QStringLiteral("default"), QString() },
                    { QStringLiteral("value"), value("name", QString()) } },
                QJsonObject { { QStringLiteral("key"), QStringLiteral("token") },
                    { QStringLiteral("group"), QStringLiteral("more") },
                    { QStringLiteral("label"), QStringLiteral("Token") },
                    { QStringLiteral("type"), QStringLiteral("secret") }, { QStringLiteral("default"), QString() },
                    { QStringLiteral("value"), QJsonValue::Null },
                    { QStringLiteral("isSet"), values.contains(QStringLiteral("token")) } },
            } },
    };
}

QJsonObject album()
{
    return { { QStringLiteral("id"), QStringLiteral("album-1") }, { QStringLiteral("title"), QStringLiteral("The Album") },
        { QStringLiteral("kind"), QStringLiteral("album") }, { QStringLiteral("trackCount"), 2 },
        { QStringLiteral("year"), 2024 },
        { QStringLiteral("artists"), QJsonArray { QJsonObject { { QStringLiteral("id"), QStringLiteral("artist-1") },
            { QStringLiteral("name"), QStringLiteral("The Artist") } } } } };
}

void replySearch(
    const FakeBackendSource& source, const QJsonValue& id, const QString& query, const QString& tag = { })
{
    QJsonArray artists;
    QJsonArray albums;
    QJsonArray tracks;
    if (!query.trimmed().isEmpty() && query != QStringLiteral("nothing")) {
        if (source.searchFails || query == QStringLiteral("fail")) {
            replyError(id, 1300, QStringLiteral("search failed"));
            return;
        }
        const QString suffix = tag.isEmpty() ? QString() : QStringLiteral("-") + tag;
        artists = QJsonArray {
            QJsonObject { { QStringLiteral("id"), QStringLiteral("artist-1") + suffix },
                { QStringLiteral("name"), QStringLiteral("The Artist") } },
            QJsonObject { { QStringLiteral("id"), QStringLiteral("artist-2") + suffix },
                { QStringLiteral("name"), QStringLiteral("Another Artist") } },
        };
        QJsonObject foundAlbum = album();
        // One with something to read about it is looked for by its id.
        foundAlbum.insert(QStringLiteral("id"),
            query.startsWith(QStringLiteral("about-")) ? query : QStringLiteral("album-1") + suffix);
        albums.append(foundAlbum);
        for (int i = 1; i <= 3; ++i) {
            const QString trackId = QStringLiteral("%1-%2%3-%4").arg(source.id, query, suffix).arg(i);
            tracks.append(QJsonObject { { QStringLiteral("id"), trackId },
                { QStringLiteral("title"), trackId }, { QStringLiteral("artists"), QJsonArray {} },
                { QStringLiteral("durationMs"), 180000 } });
        }
    }
    if (!tracks.isEmpty() && query == QStringLiteral("duplicates")) {
        artists.append(artists.first());
        albums.append(albums.first());
        tracks.append(tracks.first());
    }
    reply(id, { { QStringLiteral("artists"), artists }, { QStringLiteral("albums"), albums },
        { QStringLiteral("tracks"), tracks } });
}

// An album with something to read about it, by its id: "about-long",
// "about-short", "about-text" (no link), "about-link" (no text).
QJsonObject describedAlbum(const QString& albumId)
{
    QJsonObject result = album();
    result.insert(QStringLiteral("id"), albumId);
    result.insert(QStringLiteral("title"), albumId);
    if (albumId != QStringLiteral("about-link")) {
        const QString line = QStringLiteral("The Album is the third studio album by The Artist, released in 2024. ");
        result.insert(QStringLiteral("description"),
            line.repeated(albumId == QStringLiteral("about-long") ? 60 : 1) + QStringLiteral("\n\nFrom Wikipedia"));
    }
    if (albumId != QStringLiteral("about-text")) {
        const auto link = [](const QString& url) {
            return QJsonObject { { QStringLiteral("title"), QStringLiteral("Wikipedia") }, { QStringLiteral("url"), url },
                { QStringLiteral("kind"), QStringLiteral("wikipedia") } };
        };
        result.insert(QStringLiteral("links"), QJsonArray { link(QStringLiteral("https://example.invalid/wiki/Album")),
            link(QStringLiteral("javascript:alert(1)")) });
    }
    return result;
}

QJsonObject artistDetails(const QString& artistId)
{
    const auto link = [](const QString& url) {
        return QJsonObject { { QStringLiteral("title"), url }, { QStringLiteral("url"), url },
            { QStringLiteral("kind"), QStringLiteral("official") } };
    };
    QJsonObject details { { QStringLiteral("id"), artistId },
        { QStringLiteral("name"), artistId == QStringLiteral("artist-1") ? QStringLiteral("The Artist") : artistId },
        { QStringLiteral("webUrl"), artistId == QStringLiteral("artist-2") ? QStringLiteral("https://example.invalid/page")
                                                                          : QStringLiteral("file:///artist") },
        { QStringLiteral("genres"), QJsonArray { QStringLiteral("Electronic") } },
        { QStringLiteral("countries"), QJsonArray { QStringLiteral("Norway") } },
        { QStringLiteral("listeners"), QStringLiteral("100") },
        { QStringLiteral("links"), QJsonArray { link(QStringLiteral("https://example.invalid/artist")),
            link(QStringLiteral("javascript:alert(1)")), link(QStringLiteral("file:///artist")) } },
        { QStringLiteral("albums"), QJsonArray { album() } },
        { QStringLiteral("similar"), QJsonArray { QJsonObject { { QStringLiteral("id"), QStringLiteral("artist-2") },
            { QStringLiteral("name"), QStringLiteral("Another Artist") } } } } };
    if (artistId == QStringLiteral("artist-1"))
        details.insert(QStringLiteral("popular"), QJsonObject { { QStringLiteral("id"), QStringLiteral("popular-1") },
            { QStringLiteral("title"), QStringLiteral("Popular") }, { QStringLiteral("kind"), QStringLiteral("artistTracks") },
            { QStringLiteral("trackCount"), 2 } });
    return details;
}

QJsonObject capabilities()
{
    QJsonObject caps = {
        { QStringLiteral("playback"),
            QJsonObject { { QStringLiteral("providesStream"), true }, { QStringLiteral("resolveStream"), true },
                { QStringLiteral("selfPlayback"), false },
                { QStringLiteral("controls"),
                    QJsonObject { { QStringLiteral("pause"), false }, { QStringLiteral("seek"), false },
                        { QStringLiteral("volume"), false } } } } },
        { QStringLiteral("browse"),
            QJsonObject { { QStringLiteral("playlists"), true }, { QStringLiteral("likedTracks"), true },
                { QStringLiteral("radio"), false },
                { QStringLiteral("search"), !qEnvironmentVariableIsSet("CLOUDMUS_FAKE_NO_SEARCH") },
                { QStringLiteral("editPlaylists"), true },
                { QStringLiteral("artists"), !qEnvironmentVariableIsSet("CLOUDMUS_FAKE_NO_CATALOG_PAGES") },
                { QStringLiteral("albums"), !qEnvironmentVariableIsSet("CLOUDMUS_FAKE_NO_CATALOG_PAGES") } } },
        { QStringLiteral("feedback"),
            QJsonObject { { QStringLiteral("like"), true }, { QStringLiteral("dislike"), true },
                { QStringLiteral("skip"), false }, { QStringLiteral("played"), true } } },
        { QStringLiteral("connectionCheck"), true },
        { QStringLiteral("download"), true },
        { QStringLiteral("downloadControl"), true },
        { QStringLiteral("downloadFromStream"), true },
        { QStringLiteral("localization"),
            QJsonObject { { QStringLiteral("locales"),
                QJsonArray { QStringLiteral("en"), QStringLiteral("de"), QStringLiteral("ru") } } } },
        { QStringLiteral("auth"), QJsonObject { { QStringLiteral("required"), false } } },
    };
    auto browse = caps.value(QStringLiteral("browse")).toObject();
    const auto saved = qEnvironmentVariable("CLOUDMUS_FAKE_SAVED");
    browse.insert(QStringLiteral("savedArtists"), saved == QStringLiteral("both") || saved == QStringLiteral("artists"));
    browse.insert(QStringLiteral("savedAlbums"), saved == QStringLiteral("both") || saved == QStringLiteral("albums"));
    caps.insert(QStringLiteral("browse"), browse);
    // Switched by a test: a source to sign in to.
    if (qEnvironmentVariable("CLOUDMUS_FAKE_AUTH") == QStringLiteral("1")) {
        caps.insert(QStringLiteral("auth"), QJsonObject { { QStringLiteral("required"), true } });
    }
    // Switched by a test: a source with settings of its own.
    if (qEnvironmentVariable("CLOUDMUS_FAKE_SETTINGS") == QStringLiteral("1"))
        caps.insert(QStringLiteral("settings"), true);
    // Switched by a test: a source that can't save tracks itself.
    if (qEnvironmentVariable("CLOUDMUS_FAKE_DOWNLOAD") == QStringLiteral("0"))
        caps.insert(QStringLiteral("download"), false);
    // Switched by a test: a source that only reads local files.
    if (qEnvironmentVariable("CLOUDMUS_FAKE_NETWORK") == QStringLiteral("0"))
        caps.insert(QStringLiteral("network"), false);
    return caps;
}

} // namespace

QStringList fakeBackendArgv()
{
    return { QCoreApplication::applicationFilePath(), QString::fromLatin1(kFakeBackendArgument) };
}

void installFakeBackendManifest()
{
    installFakeBackendManifests({ { QStringLiteral("fake"), QStringLiteral("Fake Source") } });
}

void installFakeBackendManifests(const QList<FakeBackendSource>& sources)
{
    qunsetenv("CLOUDMUS_DEV_BACKENDS");
    QDir dir(Config::configHome() + QStringLiteral("/cloudmus/backends.d"));
    dir.removeRecursively();
    dir.mkpath(QStringLiteral("."));
    for (const auto& source : sources) {
        const QStringList argv = fakeBackendArgv()
            + QStringList { source.id, source.name, QString::number(source.searchDelayMs),
                QString::number(source.searchFails) };
        const QJsonObject manifest {
            { QStringLiteral("id"), source.id },
            { QStringLiteral("name"), source.name },
            { QStringLiteral("argv"), QJsonArray::fromStringList(argv) },
            { QStringLiteral("protocolVersion"), QStringLiteral("2.5") },
        };
        QFile file(dir.filePath(source.id + QStringLiteral(".json")));
        file.open(QIODevice::WriteOnly);
        file.write(QJsonDocument(manifest).toJson());
    }
}

int runFakeBackend(int argc, char** argv)
{
    const FakeBackendSource source = argc == 4
        ? FakeBackendSource { QString::fromUtf8(argv[0]), QString::fromUtf8(argv[1]),
            QByteArray(argv[2]).toInt(), QByteArray(argv[3]) == "1" }
        : FakeBackendSource { QStringLiteral("fake"), QStringLiteral("Fake Source") };
    QThreadPool searchReplies;
    QJsonValue heldSearchRequest;
    // A catalog.downloadTrack of the track "slow" waits here, unanswered,
    // until a catalog.cancelDownload for it.
    // The language the front asked for, in initialize or after.
    QString locale = QStringLiteral("en");
    // settings.update's, for settings.describe. Kept while the process lives.
    QJsonObject settingValues;
    QJsonValue slowDownloadRequestId;
    QString slowDownloadId;
    QJsonValue heldArtistRequest;
    bool failedArtistOnce = false;
    QJsonArray savedArtists;
    QJsonArray savedAlbums;
    bool holdSavedList = false;
    bool rejectSavedList = false;
    bool rejectSave = false;
    QJsonValue heldSavedListId;
    QJsonObject heldSavedList;
    bool failSearch = source.searchFails;
    QString searchTag;
    int skipCount = 0;
    int topUpCount = 0;
    // The feedback and playlist edits that reached it, in order — what a
    // test asks with fake.received.
    QJsonArray received;
    QJsonArray catalogRequests;
    std::string line;
    while (std::getline(std::cin, line)) {
        const QJsonObject request = QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
        const QString method = request.value(QStringLiteral("method")).toString();
        const QJsonValue id = request.value(QStringLiteral("id"));
        if (id.isUndefined())
            continue; // a notification from the front — nothing to answer

        if (method == QStringLiteral("connection.check")) {
            reply(id,
                { { QStringLiteral("state"),
                    networkIsDown() ? QStringLiteral("offline") : QStringLiteral("online") } });
            continue;
        }
        if (method == QStringLiteral("fake.releaseArtist")) {
            if (!heldArtistRequest.isNull())
                reply(heldArtistRequest, artistDetails(QStringLiteral("held")));
            heldArtistRequest = QJsonValue();
            reply(id, {});
            continue;
        }
        if (method == QStringLiteral("fake.savedControl")) {
            const auto params = request.value(QStringLiteral("params")).toObject();
            holdSavedList = params.value(QStringLiteral("hold")).toBool();
            rejectSavedList = params.value(QStringLiteral("rejectList")).toBool();
            rejectSave = params.value(QStringLiteral("rejectSave")).toBool();
            if (params.value(QStringLiteral("release")).toBool() && !heldSavedListId.isNull()) {
                reply(heldSavedListId, heldSavedList);
                heldSavedListId = {};
            }
            if (params.value(QStringLiteral("seed")).toBool()) {
                savedArtists = QJsonArray { QJsonObject { { QStringLiteral("id"), QStringLiteral("artist-1") },
                    { QStringLiteral("name"), QStringLiteral("The Artist") } } };
                savedAlbums = QJsonArray { album() };
            }
            reply(id, {});
            continue;
        }
        if (method == QStringLiteral("fake.searchControl")) {
            const auto params = request.value(QStringLiteral("params")).toObject();
            if (params.contains(QStringLiteral("fail")))
                failSearch = params.value(QStringLiteral("fail")).toBool();
            if (params.contains(QStringLiteral("tag")))
                searchTag = params.value(QStringLiteral("tag")).toString();
            reply(id, {});
            continue;
        }
        if (method == QStringLiteral("fake.received")) {
            reply(id, { { QStringLiteral("calls"), received } });
            continue;
        }
        if (method == QStringLiteral("fake.catalogRequests")) {
            reply(id, { { QStringLiteral("calls"), catalogRequests } });
            continue;
        }
        if (method == QStringLiteral("fake.authenticate")) {
            notify(QStringLiteral("auth/statusChanged"), { { QStringLiteral("status"), QStringLiteral("authenticated") } });
            reply(id, {});
            continue;
        }
        if (method == QStringLiteral("catalog.search") || method == QStringLiteral("catalog.listTracks")) {
            catalogRequests.append(QJsonObject { { QStringLiteral("method"), method },
                { QStringLiteral("params"), request.value(QStringLiteral("params")) } });
        }
        if (networkIsDown()
            && (method.startsWith(QStringLiteral("catalog.")) || method.startsWith(QStringLiteral("playback."))
                || method.startsWith(QStringLiteral("feedback.")))) {
            replyOffline(id);
            continue;
        }
        if (method.startsWith(QStringLiteral("feedback.")) || method == QStringLiteral("catalog.addToPlaylist")
            || method == QStringLiteral("catalog.removeFromPlaylist") || method == QStringLiteral("catalog.setSaved"))
            received.append(QJsonObject { { QStringLiteral("method"), method },
                { QStringLiteral("params"), request.value(QStringLiteral("params")) } });

        if (method == QStringLiteral("settings.describe")) {
            reply(id, settingsDescription(settingValues));
            continue;
        }
        if (method == QStringLiteral("settings.update")) {
            const QJsonObject values
                = request.value(QStringLiteral("params")).toObject().value(QStringLiteral("values")).toObject();
            if (values.value(QStringLiteral("name")).toString() == QStringLiteral("bad")) {
                send({ { QStringLiteral("jsonrpc"), QStringLiteral("2.0") }, { QStringLiteral("id"), id },
                    { QStringLiteral("error"),
                        QJsonObject { { QStringLiteral("code"), -32602 },
                            { QStringLiteral("message"), QStringLiteral("invalid") },
                            { QStringLiteral("data"),
                                QJsonObject { { QStringLiteral("key"), QStringLiteral("name") },
                                    { QStringLiteral("message"), QStringLiteral("Not that name") } } } } } });
                continue;
            }
            for (auto it = values.constBegin(); it != values.constEnd(); ++it)
                settingValues.insert(it.key(), it.value());
            reply(id, { });
            continue;
        }

        if (method == QStringLiteral("initialize")) {
            locale = request.value(QStringLiteral("params"))
                         .toObject()
                         .value(QStringLiteral("locale"))
                         .toString(QStringLiteral("en"));
            reply(id,
                { { QStringLiteral("protocolVersion"), QStringLiteral("2.5") },
                    { QStringLiteral("source"),
                        QJsonObject { { QStringLiteral("id"), source.id },
                            { QStringLiteral("name"), source.name },
                            { QStringLiteral("description"), QStringLiteral("locale=%1").arg(locale) } } },
                    { QStringLiteral("capabilities"), capabilities() } });
        } else if (method == QStringLiteral("localization.setLanguage")) {
            locale = request.value(QStringLiteral("params")).toObject().value(QStringLiteral("locale")).toString();
            reply(id,
                { { QStringLiteral("locale"), locale },
                    { QStringLiteral("description"), QStringLiteral("locale=%1").arg(locale) } });
        } else if (method == QStringLiteral("fake.currentLocale")) {
            // Not part of the protocol: lets a test see what the front set.
            reply(id, { { QStringLiteral("locale"), locale } });
        } else if (method == QStringLiteral("catalog.listPlaylists")) {
            // A notification ahead of the reply, as a real backend may send
            // one at any time.
            notify(QStringLiteral("error"),
                { { QStringLiteral("code"), 1200 }, { QStringLiteral("message"), QStringLiteral("heads up") } });
            QJsonArray playlists {
                QJsonObject { { QStringLiteral("id"), QStringLiteral("p1") },
                    { QStringLiteral("title"), QStringLiteral("First") }, { QStringLiteral("trackCount"), 2 },
                    { QStringLiteral("kind"), QStringLiteral("playlist") }, { QStringLiteral("editable"), true } },
                // Saved from someone else — not the user's to edit.
                QJsonObject { { QStringLiteral("id"), QStringLiteral("p2") },
                    { QStringLiteral("title"), QStringLiteral("Saved") }, { QStringLiteral("trackCount"), 5 },
                    { QStringLiteral("kind"), QStringLiteral("playlist") } },
            };
            // A folder inside the first, for a test that asks for it.
            // ("many": a lot, as a library by artist has.)
            if (qEnvironmentVariableIsSet("CLOUDMUS_FAKE_SUBFOLDER")) {
                const int count = qEnvironmentVariable("CLOUDMUS_FAKE_SUBFOLDER") == QStringLiteral("many") ? 300 : 1;
                for (int i = 0; i < count; ++i)
                    playlists.append(QJsonObject { { QStringLiteral("id"), QStringLiteral("p%1").arg(i + 3) },
                        { QStringLiteral("title"),
                            i == 0 ? QStringLiteral("Inside") : QStringLiteral("Folder %1").arg(i) },
                        { QStringLiteral("trackCount"), 2 }, { QStringLiteral("kind"), QStringLiteral("playlist") },
                        { QStringLiteral("parentId"), QStringLiteral("p1") } });
            }
            // Tests can change what this source lists without restarting it.
            QFile extra(qEnvironmentVariable("CLOUDMUS_FAKE_PLAYLISTS_FILE"));
            if (!extra.fileName().isEmpty() && extra.open(QIODevice::ReadOnly)) {
                for (const auto& playlist : QJsonDocument::fromJson(extra.readAll()).array())
                    playlists.append(playlist);
            }
            reply(id, { { QStringLiteral("playlists"), playlists } });
        } else if (method == QStringLiteral("catalog.search")) {
            const QString query
                = request.value(QStringLiteral("params")).toObject().value(QStringLiteral("query")).toString();
            const QJsonValue previous = heldSearchRequest;
            const bool hold = query == QStringLiteral("held");
            heldSearchRequest = hold ? id : QJsonValue();
            if (hold && previous.isNull())
                continue;

            FakeBackendSource replySource = source;
            replySource.searchFails = failSearch;
            const auto respond = [replySource, id, query, previous, hold, tag = searchTag] {
                if (!hold)
                    replySearch(replySource, id, query, tag);
                // Deliver the old result after the new one to exercise stale replies.
                if (!previous.isNull())
                    replySearch(replySource, previous, QStringLiteral("held"), tag);
            };
            if (source.searchDelayMs > 0) {
                searchReplies.start([delay = source.searchDelayMs, respond] {
                    QThread::msleep(delay);
                    respond();
                });
            } else {
                respond();
            }
        } else if (method == QStringLiteral("catalog.listSaved")) {
            const auto browse = capabilities().value(QStringLiteral("browse")).toObject();
            const QJsonObject listed {
                { QStringLiteral("artists"), browse.value(QStringLiteral("savedArtists")).toBool()
                        ? savedArtists : QJsonArray() },
                { QStringLiteral("albums"), browse.value(QStringLiteral("savedAlbums")).toBool()
                        ? savedAlbums : QJsonArray() },
            };
            if (rejectSavedList) {
                replyError(id, 1300, QStringLiteral("listing saved items failed"));
            } else if (holdSavedList) {
                heldSavedListId = id;
                heldSavedList = listed;
            } else {
                reply(id, listed);
            }
        } else if (method == QStringLiteral("catalog.setSaved")) {
            const auto params = request.value(QStringLiteral("params")).toObject();
            const bool artist = params.value(QStringLiteral("kind")).toString() == QStringLiteral("artist");
            const auto browse = capabilities().value(QStringLiteral("browse")).toObject();
            if (rejectSave || !browse.value(artist ? QStringLiteral("savedArtists") : QStringLiteral("savedAlbums")).toBool()) {
                replyError(id, 1300, QStringLiteral("saving failed"));
                continue;
            }
            const QString itemId = params.value(QStringLiteral("id")).toString();
            auto& rows = artist ? savedArtists : savedAlbums;
            for (qsizetype row = rows.size(); row-- > 0;) {
                if (rows.at(row).toObject().value(QStringLiteral("id")).toString() == itemId)
                    rows.removeAt(row);
            }
            if (params.value(QStringLiteral("saved")).toBool()) {
                QJsonObject item = artist ? QJsonObject { { QStringLiteral("name"), itemId } } : album();
                item.insert(QStringLiteral("id"), itemId);
                rows.prepend(item);
            }
            reply(id, {});
        } else if (method == QStringLiteral("catalog.getArtist")) {
            const QString artistId
                = request.value(QStringLiteral("params")).toObject().value(QStringLiteral("artistId")).toString();
            if (artistId == QStringLiteral("held")) {
                heldArtistRequest = id;
            } else if (artistId == QStringLiteral("retry") && !failedArtistOnce) {
                failedArtistOnce = true;
                replyError(id, 1300, QStringLiteral("artist lookup failed"));
            } else {
                reply(id, artistDetails(artistId));
            }
        } else if (method == QStringLiteral("catalog.listTracks")) {
            const QString playlistId
                = request.value(QStringLiteral("params")).toObject().value(QStringLiteral("playlistId")).toString();
            const bool albumTracks = playlistId == QStringLiteral("album-1");
            const auto track = [albumTracks](const QString& trackId) {
                QJsonObject result { { QStringLiteral("id"), trackId },
                    { QStringLiteral("title"), QStringLiteral("Track %1").arg(trackId) },
                    { QStringLiteral("artists"), QJsonArray {} }, { QStringLiteral("durationMs"), 180000 } };
                if (albumTracks) {
                    result.insert(QStringLiteral("artists"),
                        QJsonArray { QJsonObject { { QStringLiteral("id"), QStringLiteral("artist-1") },
                            { QStringLiteral("name"), QStringLiteral("The Artist") } } });
                    result.insert(QStringLiteral("album"), QJsonObject { { QStringLiteral("id"), QStringLiteral("album-1") },
                        { QStringLiteral("title"), QStringLiteral("The Album") } });
                }
                return result;
            };
            QJsonObject result { { QStringLiteral("tracks"),
                playlistId == QStringLiteral("blocked-list")
                    ? QJsonArray { track(QStringLiteral("blocked-1")), track(QStringLiteral("blocked-2")),
                        track(QStringLiteral("blocked-3")) }
                    : QJsonArray { track(QStringLiteral("t1")), track(QStringLiteral("t2")) } } };
            if (albumTracks) {
                QJsonObject header = album();
                header.insert(QStringLiteral("id"), QStringLiteral("changed-by-source"));
                header.insert(QStringLiteral("kind"), QStringLiteral("playlist"));
                result.insert(QStringLiteral("playlist"), header);
            }
            if (playlistId.startsWith(QStringLiteral("about-")))
                result.insert(QStringLiteral("playlist"), describedAlbum(playlistId));
            // More tracks than a page shows, and something to read about the
            // album only from the second time on.
            if (playlistId == QStringLiteral("later-long")) {
                QJsonArray many;
                for (int i = 1; i <= 40; ++i)
                    many.append(track(QStringLiteral("many-%1").arg(i)));
                result.insert(QStringLiteral("tracks"), many);
                static bool listed = false;
                if (std::exchange(listed, true)) {
                    QJsonObject header = describedAlbum(QStringLiteral("about-long"));
                    header.insert(QStringLiteral("id"), playlistId);
                    header.insert(QStringLiteral("title"), playlistId);
                    result.insert(QStringLiteral("playlist"), header);
                }
            }
            reply(id, result);
        } else if (method == QStringLiteral("catalog.listLiked")) {
            reply(id,
                { { QStringLiteral("tracks"),
                    QJsonArray { QJsonObject { { QStringLiteral("id"), QStringLiteral("old-2") },
                        { QStringLiteral("title"), QStringLiteral("Old track 2") },
                        { QStringLiteral("artists"), QJsonArray { } }, { QStringLiteral("durationMs"), 180000 },
                        { QStringLiteral("liked"), true } } } } });
        } else if (method == QStringLiteral("catalog.startRadio")
            && request.value(QStringLiteral("params")).toObject().value(QStringLiteral("seed")).toString()
                == QStringLiteral("recent-check")) {
            // A station that plays back what it was told had played lately
            // (recentTrackIds, and recentTracks' titles as the titles), for
            // a test to see what that was.
            QJsonArray tracks;
            const QJsonObject params = request.value(QStringLiteral("params")).toObject();
            const QJsonArray recent = params.value(QStringLiteral("recentTrackIds")).toArray();
            const QJsonArray recentTracks = params.value(QStringLiteral("recentTracks")).toArray();
            for (qsizetype i = 0; i < recent.size(); ++i) {
                const QString name = QStringLiteral("recent:") + recent[i].toString();
                const QString title = QStringLiteral("recent:")
                    + recentTracks.at(i).toObject().value(QStringLiteral("title")).toString();
                tracks.append(QJsonObject { { QStringLiteral("id"), name }, { QStringLiteral("title"), title },
                    { QStringLiteral("artists"), QJsonArray { } }, { QStringLiteral("durationMs"), 180000 } });
            }
            reply(id,
                { { QStringLiteral("stationId"), QStringLiteral("station") },
                    { QStringLiteral("initialTracks"), tracks } });
        } else if (method == QStringLiteral("catalog.startRadio")) {
            reply(id,
                { { QStringLiteral("stationId"), QStringLiteral("station") },
                    { QStringLiteral("initialTracks"),
                        QJsonArray { QJsonObject { { QStringLiteral("id"), QStringLiteral("old-2") },
                                         { QStringLiteral("title"), QStringLiteral("Stale old track") },
                                         { QStringLiteral("artists"), QJsonArray { } },
                                         { QStringLiteral("durationMs"), 180000 }, { QStringLiteral("liked"), false } },
                            QJsonObject { { QStringLiteral("id"), QStringLiteral("fresh") },
                                { QStringLiteral("title"), QStringLiteral("Fresh track") },
                                { QStringLiteral("artists"), QJsonArray { } },
                                { QStringLiteral("durationMs"), 180000 } } } } });
        } else if (method == QStringLiteral("catalog.getTrackPlaylists")) {
            reply(id, { { QStringLiteral("playlistIds"), QJsonArray { QStringLiteral("p1") } } });
        } else if (method == QStringLiteral("catalog.addToPlaylist")) {
            reply(id, { { QStringLiteral("trackCount"), 3 } });
        } else if (method == QStringLiteral("catalog.removeFromPlaylist")) {
            // A track id of "fail" can't be removed.
            const QString trackId
                = request.value(QStringLiteral("params")).toObject().value(QStringLiteral("trackId")).toString();
            if (trackId == QStringLiteral("fail"))
                replyError(id, 1300, QStringLiteral("not in the playlist"));
            else
                reply(id, { { QStringLiteral("trackCount"), 1 } });
        } else if (method == QStringLiteral("playback.play")) {
            // Accepted, but no stream follows: the track counts as current
            // (what the tests look at) without anything actually playing.
            // Except for "refused": its stream is one nothing answers at —
            // and for a track whose id is a URL, which is its stream.
            // "late": answered only after the front's play timeout, as a
            // source busy with a long request does, its stream right behind.
            const QString trackId
                = request.value(QStringLiteral("params")).toObject().value(QStringLiteral("trackId")).toString();
            if (trackId == QStringLiteral("late"))
                QThread::msleep(kPlayTimeoutMs + 500);
            reply(id, { { QStringLiteral("accepted"), true } });
            const QUrl input(trackId);
            const bool missingFile = qEnvironmentVariableIsSet("CLOUDMUS_FAKE_CHECK_FILES")
                && input.isLocalFile() && !QFile::exists(input.toLocalFile());
            const QString url = trackId == QStringLiteral("refused") || trackId == QStringLiteral("late")
                ? QStringLiteral("http://127.0.0.1:9/") + trackId
                : trackId.startsWith(QStringLiteral("http://")) || trackId.startsWith(QStringLiteral("file://"))
                ? trackId
                : QString();
            // "gone" and "offline": the source can't produce the stream, and
            // says why (docs/protocol.md §9.1).
            if (missingFile || trackId == QStringLiteral("gone") || trackId == QStringLiteral("offline")) {
                const bool offline = trackId == QStringLiteral("offline");
                notify(QStringLiteral("error"),
                    { { QStringLiteral("code"), offline ? 1200 : 1300 }, { QStringLiteral("message"), trackId },
                        { QStringLiteral("data"),
                            QJsonObject { { QStringLiteral("retryable"), offline },
                                { QStringLiteral("trackId"), trackId },
                                { QStringLiteral("reason"),
                                    offline ? QStringLiteral("offline") : QStringLiteral("unavailable") } } } });
            }
            if (trackId.startsWith(QStringLiteral("blocked")))
                notify(QStringLiteral("error"),
                    { { QStringLiteral("code"), 1201 }, { QStringLiteral("message"), kBlockedMessage },
                        { QStringLiteral("data"), blockedData(trackId) } });
            if (!missingFile && !url.isEmpty())
                notify(QStringLiteral("track/streamReady"),
                    { { QStringLiteral("requestId"), id }, { QStringLiteral("trackId"), trackId },
                        { QStringLiteral("stream"),
                            QJsonObject { { QStringLiteral("kind"), QStringLiteral("url") },
                                { QStringLiteral("url"), url },
                                { QStringLiteral("mimeType"), QStringLiteral("audio/mpeg") } } } });
        } else if (method == QStringLiteral("playback.resolveStream")) {
            // Only a track whose id is a URL has a stream to resolve.
            const QString trackId
                = request.value(QStringLiteral("params")).toObject().value(QStringLiteral("trackId")).toString();
            if (trackId.startsWith(QStringLiteral("blocked")))
                send({ { QStringLiteral("jsonrpc"), QStringLiteral("2.0") }, { QStringLiteral("id"), id },
                    { QStringLiteral("error"),
                        QJsonObject { { QStringLiteral("code"), 1201 }, { QStringLiteral("message"), kBlockedMessage },
                            { QStringLiteral("data"), blockedData(trackId) } } } });
            else if (trackId.startsWith(QStringLiteral("http://")) || trackId.startsWith(QStringLiteral("file://")))
                reply(id,
                    { { QStringLiteral("stream"),
                        QJsonObject { { QStringLiteral("kind"), QStringLiteral("url") },
                            { QStringLiteral("url"), trackId },
                            { QStringLiteral("mimeType"), QStringLiteral("audio/mpeg") } } } });
            else
                replyError(id, 1300, QStringLiteral("no stream"));
        } else if (method.startsWith(QStringLiteral("feedback."))) {
            // A track id of "fail" makes any feedback call fail.
            const QString trackId
                = request.value(QStringLiteral("params")).toObject().value(QStringLiteral("trackId")).toString();
            if (trackId == QStringLiteral("fail"))
                replyError(id, 1200, QStringLiteral("service down"));
            else
                reply(id, { });
            // A skip makes a radio recompute what comes next — here, for
            // the tracks that are streams (ids that are URLs): one new
            // track, a different one each time.
            if (method == QStringLiteral("feedback.skip") && trackId.startsWith(QStringLiteral("http://"))) {
                const QString name = QStringLiteral("after-skip-%1").arg(++skipCount);
                notify(QStringLiteral("radio/tracksAdded"),
                    { { QStringLiteral("stationId"), QStringLiteral("station") },
                        { QStringLiteral("replaceUpcoming"), true },
                        { QStringLiteral("tracks"),
                            QJsonArray { QJsonObject { { QStringLiteral("id"), name },
                                { QStringLiteral("title"), name }, { QStringLiteral("artists"), QJsonArray { } },
                                { QStringLiteral("durationMs"), 180000 } } } } });
            }
            // A radio tops its queue up by what the front says it has left
            // (queuedAfter) — here, once nothing is: one more track.
            const QJsonValue queuedAfter
                = request.value(QStringLiteral("params")).toObject().value(QStringLiteral("queuedAfter"));
            if (method == QStringLiteral("feedback.trackStarted") && trackId.startsWith(QStringLiteral("http://"))
                && queuedAfter.isDouble() && queuedAfter.toInt() == 0) {
                const QString name = QStringLiteral("topped-up-%1").arg(++topUpCount);
                notify(QStringLiteral("radio/tracksAdded"),
                    { { QStringLiteral("stationId"), QStringLiteral("station") },
                        { QStringLiteral("tracks"),
                            QJsonArray { QJsonObject { { QStringLiteral("id"), name },
                                { QStringLiteral("title"), name }, { QStringLiteral("artists"), QJsonArray { } },
                                { QStringLiteral("durationMs"), 180000 } } } } });
            }
        } else if (method == QStringLiteral("catalog.downloadTrack")) {
            const QJsonObject params = request.value(QStringLiteral("params")).toObject();
            const QString trackId = params.value(QStringLiteral("trackId")).toString();
            const QString downloadId = params.value(QStringLiteral("downloadId")).toString();
            const auto progress = [&](int received) {
                notify(QStringLiteral("download/progress"),
                    { { QStringLiteral("downloadId"), downloadId }, { QStringLiteral("receivedBytes"), received },
                        { QStringLiteral("totalBytes"), 100 } });
            };
            if (trackId == QStringLiteral("fail")) {
                replyError(id, 1300, QStringLiteral("no such track"));
            } else if (trackId == QStringLiteral("slow")) {
                progress(50);
                slowDownloadRequestId = id;
                slowDownloadId = downloadId;
            } else if (trackId.startsWith(QStringLiteral("http://"))) {
                // A stream: the front saves those itself, and is not to ask.
                replyError(id, 1100, QStringLiteral("saving is the front's job"));
            } else {
                progress(50);
                progress(100);
                reply(id,
                    { { QStringLiteral("path"),
                        params.value(QStringLiteral("destDir")).toString() + QStringLiteral("/") + trackId } });
            }
        } else if (method == QStringLiteral("catalog.cancelDownload")) {
            const QString downloadId
                = request.value(QStringLiteral("params")).toObject().value(QStringLiteral("downloadId")).toString();
            reply(id, { });
            if (downloadId == slowDownloadId && !slowDownloadRequestId.isUndefined()) {
                replyError(slowDownloadRequestId, 1410, QStringLiteral("Download cancelled"));
                slowDownloadRequestId = QJsonValue();
                slowDownloadId.clear();
            }
        } else if (method == QStringLiteral("auth.getStatus")) {
            // Switched by a test: not signed in.
            const bool signedOut = qEnvironmentVariable("CLOUDMUS_FAKE_SIGNED_OUT") == QStringLiteral("1");
            reply(id,
                { { QStringLiteral("status"),
                    signedOut ? QStringLiteral("unauthenticated") : QStringLiteral("authenticated") } });
        } else if (method == QStringLiteral("auth.start")) {
            reply(id, { });
            notify(QStringLiteral("auth/prompt"),
                { { QStringLiteral("methods"),
                    QJsonArray { QJsonObject { { QStringLiteral("kind"), QStringLiteral("code") },
                        { QStringLiteral("url"), QStringLiteral("https://example.com") },
                        { QStringLiteral("code"), QStringLiteral("ABCD") },
                        { QStringLiteral("expiresInSec"), 300 } } } } });
        } else if (method == QStringLiteral("auth.logout")) {
            reply(id, { });
        } else if (method == QStringLiteral("auth.submit")) {
            replyError(id, 1002, QStringLiteral("wrong password"));
        } else if (method == QStringLiteral("shutdown")) {
            reply(id, { });
            return 0;
        } else {
            replyError(id, -32601, QStringLiteral("no such method: %1").arg(method));
        }
    }
    return 0;
}

} // namespace Tests
