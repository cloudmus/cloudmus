#include "Api.h"

#include <QFile>
#include <QJsonDocument>

#include <algorithm>
#include <limits>

#include "Core.h"
#include "Key.h"
#include "OpenArtist.h"
#include "RpcMethods.h"
#include "Texts.h"

namespace WebRemote {
namespace {

using Headers = QList<QPair<QByteArray, QByteArray>>;
using Kind = Handles::Item::Kind;
using Playback::RepeatMode;

constexpr int kPositionIntervalMs = 5000;
constexpr int kCoverTimeoutMs = 20000;
// UID values go through JavaScript numbers on the page.
constexpr qint64 kMaxInteger = (qint64(1) << 53) - 1;

QByteArray compact(const QJsonObject& object) { return QJsonDocument(object).toJson(QJsonDocument::Compact); }

void json(Exchange* exchange, const QJsonObject& object, int status = 200, Headers headers = { })
{
    headers.emplaceBack("Cache-Control", "no-store");
    exchange->respond({ status, "application/json", compact(object), headers });
}

void error(Exchange* exchange, int status, const QString& message, const Headers& headers = { })
{
    json(exchange, { { QStringLiteral("error"), message } }, status, headers);
}

void noContent(Exchange* exchange, Headers headers = { })
{
    headers.emplaceBack("Cache-Control", "no-store");
    exchange->respond({ 204, { }, { }, headers });
}

bool alive(const QPointer<Exchange>& exchange) { return exchange && exchange->isOpen(); }

void sendEvent(Exchange* exchange, const QByteArray& event, const QJsonObject& data)
{
    exchange->sendEvent(event, compact(data));
}

QString repeatName(RepeatMode mode)
{
    switch (mode) {
        case RepeatMode::All:
            return QStringLiteral("all");
        case RepeatMode::One:
            return QStringLiteral("one");
        case RepeatMode::Off:
            return QStringLiteral("off");
    }
    return QStringLiteral("off");
}

std::optional<qint64> number(const QJsonObject& body, const QString& name, qint64 min = 0, qint64 max = kMaxInteger)
{
    const qint64 value = body.value(name).toInteger(-1);
    return value >= min && value <= max ? std::optional(value) : std::nullopt;
}

std::optional<qsizetype> pageArgument(const QUrlQuery& query, const QString& key, qsizetype fallback)
{
    if (!query.hasQueryItem(key))
        return fallback;
    const QString value = query.queryItemValue(key, QUrl::FullyDecoded);
    if (value.isEmpty() || !std::all_of(value.cbegin(), value.cend(), [](QChar ch) {
            return ch >= QLatin1Char('0') && ch <= QLatin1Char('9');
        }))
        return std::nullopt;
    bool valid = false;
    const quint64 parsed = value.toULongLong(&valid);
    if (!valid || parsed > quint64(std::numeric_limits<qsizetype>::max()))
        return std::nullopt;
    return qsizetype(parsed);
}

bool isAlbum(const Playlist& playlist) { return playlist.kind == QStringLiteral("album"); }

QByteArray pageType(const QString& path)
{
    if (path == QStringLiteral("/"))
        return "text/html; charset=utf-8";
    if (path == QStringLiteral("/app.js"))
        return "text/javascript; charset=utf-8";
    if (path == QStringLiteral("/style.css"))
        return "text/css; charset=utf-8";
    const qsizetype slash = path.lastIndexOf(QLatin1Char('/'));
    const auto folder = QStringView(path).first(qMax(qsizetype(0), slash));
    // Only single filenames under these directories, and only the files
    // embedded under /web-remote by CMake.
    if (folder == u"/fonts" && path.endsWith(QStringLiteral(".ttf")))
        return "font/ttf";
    if (folder == u"/icons" && path.endsWith(QStringLiteral(".svg")))
        return "image/svg+xml";
    return { };
}

QByteArray policy(const QStringList& hosts)
{
    QByteArray result = "default-src 'none'; script-src 'self'; style-src 'self'; font-src 'self'; "
                        "img-src 'self' blob:; connect-src 'self'";
    for (const QString& host : hosts)
        result += " http://" + host.toLatin1();
    return result + "; base-uri 'none'; form-action 'none'; frame-ancestors 'none'";
}

void servePage(Exchange* exchange, const QStringList& hosts)
{
    const auto& request = exchange->request();
    const QByteArray type = pageType(request.path);
    const QString path = request.path == QStringLiteral("/") ? QStringLiteral("/index.html") : request.path;
    QFile file(QStringLiteral(":/web-remote") + path);
    const Headers headers { { "Content-Security-Policy", policy(hosts) } };
    if (type.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        error(exchange, 404, QStringLiteral("not_found"), headers);
    } else if (request.method != "GET") {
        error(exchange, 405, QStringLiteral("method"), headers);
    } else {
        exchange->respond({ 200, type, file.readAll(),
            { { "Content-Security-Policy", policy(hosts) }, { "Cache-Control", "no-cache" } } });
    }
}

Headers helloHeaders(const Request& request, const QStringList& hosts)
{
    Headers headers { { "Vary", "Origin" } };
    const QByteArray origin = request.headers.value("origin");
    if (origin.startsWith("http://") && hosts.contains(QString::fromLatin1(origin.sliced(7)))) {
        headers.emplaceBack("Access-Control-Allow-Origin", origin);
        if (request.method == "OPTIONS") {
            headers.emplaceBack("Access-Control-Allow-Methods", "GET");
            headers.emplaceBack("Access-Control-Allow-Headers", "Authorization");
            if (request.headers.value("access-control-request-private-network") == "true")
                headers.emplaceBack("Access-Control-Allow-Private-Network", "true");
        }
    }
    return headers;
}

QByteArray imageType(const QByteArray& bytes)
{
    if (bytes.startsWith("\xff\xd8\xff"))
        return "image/jpeg";
    if (bytes.startsWith("\x89PNG\r\n\x1a\n"))
        return "image/png";
    if (bytes.startsWith("GIF87a") || bytes.startsWith("GIF89a"))
        return "image/gif";
    if (bytes.startsWith("RIFF") && QByteArrayView(bytes).mid(8, 4) == "WEBP")
        return "image/webp";
    return { };
}

void sendCover(Exchange* exchange, const QString& path)
{
    QFile file(path);
    if (!path.isEmpty() && file.open(QIODevice::ReadOnly)) {
        const QByteArray type = imageType(file.peek(12));
        if (!type.isEmpty()) {
            exchange->respond({ 200, type, file.readAll(), { { "Cache-Control", "no-store" } } });
            return;
        }
    }
    error(exchange, 404, QStringLiteral("not_found"));
}

} // namespace

Api::Api(App::Core& core, QObject* parent)
    : QObject(parent)
    , core_(core)
    , playerThrottle_(50, [this] { sendPlayer(); })
    , queueUpdate_(0, [this] {
        if (!streams_.isEmpty())
            broadcast("queue", queueSummary());
    })
{
    auto& nowPlaying = core_.nowPlaying();
    auto& playback = core_.playback();
    const auto playerChanged = [this] { playerThrottle_.trigger(); };
    const auto immediatePlayer = [this] {
        playerThrottle_.cancel();
        playerThrottle_.trigger();
    };
    connect(&nowPlaying, &ViewModel::NowPlaying::trackChanged, this, immediatePlayer);
    connect(&nowPlaying, &ViewModel::NowPlaying::playingChanged, this, playerChanged);
    connect(&nowPlaying, &ViewModel::NowPlaying::loadingChanged, this, playerChanged);
    connect(&nowPlaying, &ViewModel::NowPlaying::playModesChanged, this, playerChanged);
    connect(&nowPlaying, &ViewModel::NowPlaying::volumeChanged, this, playerChanged);
    connect(&nowPlaying, &ViewModel::NowPlaying::positionChanged, this, [this] {
        const qint64 duration = core_.nowPlaying().durationMs();
        const bool durationChanged = std::exchange(playerDuration_, duration) != duration;
        if (durationChanged || !core_.nowPlaying().playing() || !lastPlayerEvent_.isValid()
            || lastPlayerEvent_.hasExpired(kPositionIntervalMs))
            playerThrottle_.trigger();
    });
    connect(&nowPlaying, &ViewModel::NowPlaying::seeked, this, immediatePlayer);
    connect(&playback, &Playback::PlaybackController::queueChanged, this, &Api::queueChanged);
    connect(&playback, &Playback::PlaybackController::playOrderChanged, this, &Api::queueChanged);
    connect(&playback, &Playback::PlaybackController::preloadWindowChanged, this, &Api::checkQueueHead);
    connect(&playback, &Playback::PlaybackController::loadingChanged, this, &Api::checkQueueHead);
    connect(&playback, &Playback::PlaybackController::currentTrackAvailabilityChanged, this, &Api::checkQueueHead);
    connect(&playback, &Playback::PlaybackController::trackUnavailable, this, &Api::queueChanged);
    connect(&playback, &Playback::PlaybackController::trackAvailableAgain, this, &Api::queueChanged);
    connect(&core_.trackStates(), &Library::TrackStates::availabilityChanged, this, &Api::queueChanged);
    connect(&core_.activePlaylist(), &ViewModel::ActivePlaylist::entriesChanged, this, [this] {
        if (!core_.playback().hasQueue())
            queueChanged();
    });
}

void Api::setKey(const QString& key)
{
    if (key_ == key)
        return;
    key_ = key;
    reachedHosts_.clear();
}

void Api::setVolumeControl(VolumeControl control)
{
    volume_ = std::move(control);
    volumeChanged();
}

void Api::volumeChanged() { playerThrottle_.trigger(); }

int Api::clients() const { return int(streams_.size()); }

void Api::openEvents(Exchange* exchange)
{
    const QPointer<Exchange> stream(exchange);
    exchange->startEvents({ { "Cache-Control", "no-store" } });
    if (!stream || !stream->isStreaming())
        return;
    if (streams_.isEmpty())
        lastPlayerEvent_.start();
    streams_.append(stream);
    connect(exchange, &Exchange::closed, this, [this, stream] {
        if (streams_.removeOne(stream))
            emit clientsChanged();
    });
    const QPointer<Api> self(this);
    emit clientsChanged();
    if (!self || !alive(stream))
        return;
    sendEvent(exchange, "player", player());
    if (self && alive(stream))
        sendEvent(exchange, "queue", queueSummary());
}

void Api::broadcast(const QByteArray& event, const QJsonObject& data)
{
    const QByteArray bytes = compact(data);
    const auto streams = streams_;
    for (const auto& stream : streams) {
        if (stream)
            stream->sendEvent(event, bytes);
    }
}

void Api::sendPlayer()
{
    if (streams_.isEmpty())
        return;
    lastPlayerEvent_.start();
    broadcast("player", player());
}

void Api::queueChanged()
{
    ++queueRevision_;
    queueUpdate_.trigger();
}

void Api::checkQueueHead()
{
    const auto& playback = core_.playback();
    const int index = playback.playOrderHead();
    const quint64 uid = index >= 0 && index < playback.queue().size() ? playback.queue()[index].uid : 0;
    const int row = playback.hasQueue() ? -1 : core_.activePlaylist().savedRow();
    if (headUid_ != uid || savedRow_ != row) {
        headUid_ = uid;
        savedRow_ = row;
        queueChanged();
    }
}

QJsonObject Api::player()
{
    const auto& nowPlaying = core_.nowPlaying();
    QJsonObject object {
        { QStringLiteral("playing"), nowPlaying.playing() },
        { QStringLiteral("loading"), nowPlaying.loading() },
        { QStringLiteral("positionMs"), nowPlaying.positionMs() },
        { QStringLiteral("durationMs"), nowPlaying.durationMs() },
        { QStringLiteral("shuffle"), nowPlaying.shuffle() },
        { QStringLiteral("repeat"), repeatName(nowPlaying.repeatMode()) },
        { QStringLiteral("radio"), nowPlaying.isRadio() },
    };
    if (nowPlaying.hasTrack())
        object.insert(QStringLiteral("track"), track(nowPlaying.sourceId(), nowPlaying.track()));
    const int volume = volume_.level ? (volume_.set ? volume_.level() : -1) : nowPlaying.volume();
    if (volume >= 0)
        object.insert(QStringLiteral("volume"), volume);
    return object;
}

QJsonObject Api::queueSummary() const
{
    const auto& playback = core_.playback();
    const bool editable = playback.hasQueue();
    return {
        { QStringLiteral("revision"), qint64(queueRevision_) },
        { QStringLiteral("total"), editable ? playback.queue().size() : core_.activePlaylist().count() },
        { QStringLiteral("current"),
            editable ? playback.playOrder().indexOf(playback.playOrderHead()) : core_.activePlaylist().savedRow() },
    };
}

QJsonObject Api::queuePage(qsizetype offset, qsizetype limit)
{
    auto& playback = core_.playback();
    const bool editable = playback.hasQueue();
    const auto order = editable ? playback.playOrder() : QVector<int>();
    const auto saved = editable ? QVector<Playback::QueueEntry>() : core_.activePlaylist().entries();
    const auto& entries = editable ? playback.queue() : saved;
    const qsizetype total = entries.size();
    offset = qMin(offset, total);
    const qsizetype end = offset + qMin(limit, total - offset);
    const int head = playback.playOrderHead();
    QJsonArray rows;
    for (qsizetype i = offset; i < end; ++i) {
        const qsizetype index = editable ? order[i] : i;
        const auto& entry = entries[index];
        QJsonObject row { { QStringLiteral("track"), track(entry.sourceId, entry.track) } };
        if (editable) {
            row.insert(QStringLiteral("uid"), qint64(entry.uid));
            if (index == head)
                row.insert(QStringLiteral("fixed"), true);
        }
        if (core_.trackStates().state(entry.sourceId, entry.track.id).unavailable
            || playback.isUnavailable(entry.sourceId, entry.track.id))
            row.insert(QStringLiteral("unavailable"), true);
        rows.append(row);
    }
    return {
        { QStringLiteral("revision"), qint64(queueRevision_) },
        { QStringLiteral("total"), total },
        { QStringLiteral("current"), editable ? order.indexOf(head) : core_.activePlaylist().savedRow() },
        { QStringLiteral("offset"), offset },
        { QStringLiteral("editable"), editable },
        { QStringLiteral("entries"), rows },
    };
}

QString Api::sourceName(const QString& sourceId) const
{
    if (sourceId.isEmpty())
        return { };
    if (const auto* client = core_.sourceManager().client(sourceId); client && !client->sourceName().isEmpty())
        return client->sourceName();
    if (const QString known = core_.sources().model().sourceName(sourceId); !known.isEmpty())
        return known;
    // A restored queue can be there before its source has started.
    auto& sources = core_.sourceManager();
    for (const auto& manifest : sources.manifests()) {
        if (manifest.id == sourceId)
            return sources.displayName(manifest);
    }
    return { };
}

void Api::addCover(QJsonObject& object, const QString& sourceId, const std::optional<QString>& url)
{
    if (!url || url->isEmpty())
        return;
    core_.coverArtCache().assignSource(sourceId, *url);
    object.insert(QStringLiteral("cover"), handles_.add({ .kind = Kind::Cover, .sourceId = sourceId, .id = *url }));
}

QJsonObject Api::track(const QString& sourceId, const Track& value)
{
    const auto linkedArtists = core_.trackActions().artists(sourceId, value);
    QJsonArray artists;
    for (const auto& performer : value.artists) {
        QJsonObject item { { QStringLiteral("name"), performer.name } };
        if (std::any_of(linkedArtists.cbegin(), linkedArtists.cend(),
                [&](const Artist& linked) { return linked.id == performer.id; })) {
            item.insert(QStringLiteral("id"),
                handles_.add(
                    { .kind = Kind::Artist, .sourceId = sourceId, .id = performer.id, .name = performer.name }));
        }
        artists.append(item);
    }
    QJsonObject object {
        { QStringLiteral("id"), handles_.add({ .kind = Kind::Track, .sourceId = sourceId, .track = value }) },
        { QStringLiteral("title"), value.title },
        { QStringLiteral("artists"), artists },
        { QStringLiteral("durationMs"), value.durationMs },
        { QStringLiteral("source"), sourceName(sourceId) },
    };
    if (value.album) {
        QJsonObject item { { QStringLiteral("title"), value.album->title } };
        if (const auto openable = core_.trackActions().album(sourceId, value))
            item.insert(
                QStringLiteral("id"), handles_.add({ .kind = Kind::Album, .sourceId = sourceId, .album = *openable }));
        object.insert(QStringLiteral("album"), item);
    }
    const auto albumCover = value.album ? value.album->coverUrl : std::nullopt;
    addCover(object, sourceId, value.coverUrl && !value.coverUrl->isEmpty() ? value.coverUrl : albumCover);
    if (value.explicit_.value_or(false))
        object.insert(QStringLiteral("explicit"), true);
    if (value.video.value_or(false))
        object.insert(QStringLiteral("video"), true);
    return object;
}

QJsonObject Api::artist(
    const QString& sourceId, const QString& id, const QString& name, const std::optional<QString>& coverUrl)
{
    QJsonObject object { { QStringLiteral("name"), name }, { QStringLiteral("source"), sourceName(sourceId) } };
    if (!id.isEmpty() && core_.trackActions().supportsBrowse(sourceId, QStringLiteral("artists")))
        object.insert(
            QStringLiteral("id"), handles_.add({ .kind = Kind::Artist, .sourceId = sourceId, .id = id, .name = name }));
    addCover(object, sourceId, coverUrl);
    return object;
}

QJsonObject Api::album(const QString& sourceId, const Playlist& value)
{
    const auto linkedArtists = core_.trackActions().artists(sourceId, value);
    QJsonArray artists;
    if (value.artists) {
        for (const auto& performer : *value.artists) {
            QJsonObject item { { QStringLiteral("name"), performer.name } };
            if (std::any_of(linkedArtists.cbegin(), linkedArtists.cend(),
                    [&](const PlaylistArtist& linked) { return linked.id == performer.id; })) {
                item.insert(QStringLiteral("id"),
                    handles_.add(
                        { .kind = Kind::Artist, .sourceId = sourceId, .id = performer.id, .name = performer.name }));
            }
            artists.append(item);
        }
    }
    QJsonObject object {
        { QStringLiteral("title"), value.title },
        { QStringLiteral("artists"), artists },
        { QStringLiteral("source"), sourceName(sourceId) },
    };
    if (!value.id.isEmpty() && core_.trackActions().supportsBrowse(sourceId, QStringLiteral("albums")))
        object.insert(
            QStringLiteral("id"), handles_.add({ .kind = Kind::Album, .sourceId = sourceId, .album = value }));
    if (value.year)
        object.insert(QStringLiteral("year"), *value.year);
    addCover(object, sourceId, value.coverUrl);
    return object;
}

QJsonArray Api::tracks(const QString& sourceId, const QList<Track>& values)
{
    QJsonArray list;
    for (const Track& value : values)
        list.append(track(sourceId, value));
    return list;
}

namespace {
enum class Action {
    Play,
    Pause,
    Next,
    Previous,
    Seek,
    Volume,
    Shuffle,
    Repeat,
    PlayEntry,
    Remove,
    Move,
    Add
};
const QHash<QString, Action> kActions {
    { QStringLiteral("/api/player/play"), Action::Play },
    { QStringLiteral("/api/player/pause"), Action::Pause },
    { QStringLiteral("/api/player/next"), Action::Next },
    { QStringLiteral("/api/player/previous"), Action::Previous },
    { QStringLiteral("/api/player/seek"), Action::Seek },
    { QStringLiteral("/api/player/volume"), Action::Volume },
    { QStringLiteral("/api/player/shuffle"), Action::Shuffle },
    { QStringLiteral("/api/player/repeat"), Action::Repeat },
    { QStringLiteral("/api/queue/play"), Action::PlayEntry },
    { QStringLiteral("/api/queue/remove"), Action::Remove },
    { QStringLiteral("/api/queue/move"), Action::Move },
    { QStringLiteral("/api/queue/add"), Action::Add },
};
}

int Api::action(const QString& path, const QJsonObject& body)
{
    auto& nowPlaying = core_.nowPlaying();
    auto& playback = core_.playback();
    switch (kActions[path]) {
        case Action::Play:
        case Action::Pause:
        case Action::Next:
        case Action::Previous:
            if (!body.isEmpty())
                return 400;
            switch (kActions[path]) {
                case Action::Play:
                    nowPlaying.play();
                    break;
                case Action::Pause:
                    nowPlaying.pause();
                    break;
                case Action::Next:
                    nowPlaying.next();
                    break;
                case Action::Previous:
                    nowPlaying.previous();
                    break;
                default:
                    Q_UNREACHABLE();
            }
            break;
        case Action::Seek: {
            const auto position = number(body, QStringLiteral("positionMs"));
            if (body.size() != 1 || !position)
                return 400;
            nowPlaying.seek(*position);
            break;
        }
        case Action::Volume: {
            const auto volume = number(body, QStringLiteral("volume"), 0, 100);
            if (body.size() != 1 || !volume)
                return 400;
            if (volume_.level || volume_.set) {
                if (volume_.set && (!volume_.level || volume_.level() >= 0))
                    volume_.set(int(*volume));
            } else {
                nowPlaying.setVolume(int(*volume));
            }
            break;
        }
        case Action::Shuffle: {
            const auto on = body.value(QStringLiteral("on"));
            if (body.size() != 1 || !on.isBool())
                return 400;
            nowPlaying.setShuffle(on.toBool());
            break;
        }
        case Action::Repeat: {
            const auto mode = body.value(QStringLiteral("mode")).toString();
            if (body.size() != 1)
                return 400;
            if (mode == QStringLiteral("off"))
                nowPlaying.setRepeatMode(RepeatMode::Off);
            else if (mode == QStringLiteral("all"))
                nowPlaying.setRepeatMode(RepeatMode::All);
            else if (mode == QStringLiteral("one"))
                nowPlaying.setRepeatMode(RepeatMode::One);
            else
                return 400;
            break;
        }
        case Action::PlayEntry: {
            if (body.size() != 1)
                return 400;
            if (const auto index = number(body, QStringLiteral("index"), 0, std::numeric_limits<int>::max())) {
                if (playback.hasQueue() || *index >= core_.activePlaylist().count())
                    return 409;
                core_.activePlaylist().playRow(int(*index));
                break;
            }
            const auto uid = number(body, QStringLiteral("uid"), 1);
            if (!uid)
                return 400;
            const auto& queue = playback.queue();
            const auto entry = std::find_if(queue.cbegin(), queue.cend(),
                [uid](const Playback::QueueEntry& candidate) { return candidate.uid == quint64(*uid); });
            if (entry == queue.cend())
                return 409;
            playback.playAt(int(entry - queue.cbegin()));
            break;
        }
        case Action::Remove: {
            const auto uid = number(body, QStringLiteral("uid"), 1);
            if (body.size() != 1 || !uid)
                return 400;
            if (!playback.removeFromQueue(*uid))
                return 409;
            break;
        }
        case Action::Move: {
            const auto uid = number(body, QStringLiteral("uid"), 1);
            const auto before = number(body, QStringLiteral("before"));
            if (body.size() != 2 || !uid || !before)
                return 400;
            if (!playback.moveInQueue(*uid, *before))
                return 409;
            break;
        }
        case Action::Add: {
            const auto handle = body.value(QStringLiteral("track"));
            const QString where = body.value(QStringLiteral("where")).toString();
            if (body.size() != 2 || !handle.isString()
                || (where != QStringLiteral("next") && where != QStringLiteral("end")))
                return 400;
            const auto item = handles_.find(handle.toString(), Kind::Track);
            if (!item)
                return 410;
            if (where == QStringLiteral("next"))
                core_.trackActions().playNext(item->sourceId, item->track);
            else
                core_.trackActions().addToQueue(item->sourceId, item->track);
            break;
        }
    }
    return 204;
}

struct Api::SearchBatch {
    struct Answer {
        ViewModel::Search::Source source;
        std::optional<SearchResult> result;
    };
    QPointer<Exchange> exchange;
    QList<Answer> answers;
    qsizetype pending = 0;
};

void Api::search(Exchange* exchange)
{
    const QString query = exchange->request().query.queryItemValue(QStringLiteral("q"), QUrl::FullyDecoded).trimmed();
    auto batch = std::make_shared<SearchBatch>();
    batch->exchange = exchange;
    if (!query.isEmpty()) {
        for (const auto& source : core_.search().sources()) {
            if (source.enabled)
                batch->answers.append({ source, std::nullopt });
        }
    }
    if (batch->answers.isEmpty()) {
        json(exchange,
            {
                { QStringLiteral("artists"), QJsonArray() },
                { QStringLiteral("albums"), QJsonArray() },
                { QStringLiteral("tracks"), QJsonArray() },
                { QStringLiteral("failed"), QJsonArray() },
            });
        return;
    }

    const QString preferred = core_.activePlaylist().context().sourceId;
    const auto preferredSource = std::find_if(batch->answers.cbegin(), batch->answers.cend(),
        [&](const SearchBatch::Answer& answer) { return answer.source.id == preferred; });
    if (preferredSource != batch->answers.cend())
        batch->answers.move(preferredSource - batch->answers.cbegin(), 0);

    batch->pending = batch->answers.size();
    for (qsizetype i = 0; i < batch->answers.size(); ++i)
        searchSource(batch, i, query).detach();
}

Rpc::Task<void> Api::searchSource(std::shared_ptr<SearchBatch> batch, qsizetype index, QString query)
{
    const QPointer<Api> self(this);
    auto& answer = batch->answers[index];
    if (auto* client = core_.sourceManager().client(answer.source.id); client && client->available()) {
        try {
            const SearchParams params { query };
            answer.result = co_await Rpc::catalogSearch(*client, params);
        } catch (const std::exception&) {
            // Only the source name can be sent, even if the error echoed the query.
        }
    }
    if (!self || !alive(batch->exchange) || --batch->pending != 0)
        co_return;

    QStringList ids;
    QList<SearchResult> answers;
    QJsonArray failed;
    for (auto& response : batch->answers) {
        if (response.result) {
            response.result->albums.removeIf([](const Playlist& item) { return !isAlbum(item); });
            ViewModel::Search::deduplicateResult(*response.result);
            ids.append(response.source.id);
            answers.append(std::move(*response.result));
        } else {
            failed.append(response.source.name);
        }
    }
    QList<ViewModel::Search::ArtistRow> artistRows;
    QList<ViewModel::Search::AlbumRow> albumRows;
    QList<ViewModel::Search::TrackRow> trackRows;
    ViewModel::Search::mergeResults(ids, answers, artistRows, albumRows, trackRows);
    QJsonArray artists;
    QJsonArray albums;
    QJsonArray tracks;
    for (const auto& row : artistRows)
        artists.append(artist(row.sourceId, row.artist.id, row.artist.name, row.artist.coverUrl));
    for (const auto& row : albumRows)
        albums.append(album(row.sourceId, row.album));
    for (const auto& row : trackRows)
        tracks.append(track(row.sourceId, row.track));
    json(batch->exchange,
        {
            { QStringLiteral("artists"), artists },
            { QStringLiteral("albums"), albums },
            { QStringLiteral("tracks"), tracks },
            { QStringLiteral("failed"), failed },
        });
}

Rpc::Task<void> Api::openArtist(QPointer<Exchange> exchange, Handles::Item item)
{
    const QPointer<Api> self(this);
    QPointer<Rpc::RpcClient> client(core_.sourceManager().client(item.sourceId));
    if (!client || !client->available()
        || !core_.trackActions().supportsBrowse(item.sourceId, QStringLiteral("artists"))) {
        error(exchange, 502, QStringLiteral("source"));
        co_return;
    }
    try {
        const GetArtistParams params { item.id };
        const auto details = co_await Rpc::catalogGetArtist(*client, params);
        if (!self || !alive(exchange))
            co_return;
        QList<Track> popular;
        // Popular tracks come from the catalog's artist collection only.
        if (details.popular && details.popular->kind == QStringLiteral("artistTracks")) {
            if (!client || !client->available()) {
                error(exchange, 502, QStringLiteral("source"));
                co_return;
            }
            const ListTracksParams popularParams { details.popular->id, std::nullopt };
            popular = (co_await Rpc::catalogListTracks(*client, popularParams)).tracks;
            if (!self || !alive(exchange))
                co_return;
        }
        QJsonArray albums;
        QJsonArray similar;
        for (const auto& release : details.albums) {
            if (isAlbum(release))
                albums.append(album(item.sourceId, release));
        }
        for (const auto& performer : details.similar)
            similar.append(artist(item.sourceId, performer.id, performer.name, performer.coverUrl));
        QJsonObject object {
            { QStringLiteral("artist"), artist(item.sourceId, item.id, details.name, details.coverUrl) },
            { QStringLiteral("facts"), ViewModel::OpenArtist::factsFor(details) },
            { QStringLiteral("albums"), albums },
            { QStringLiteral("similar"), similar },
            { QStringLiteral("popular"), tracks(item.sourceId, popular) },
        };
        if (details.description)
            object.insert(QStringLiteral("description"), *details.description);
        json(exchange, object);
    } catch (const std::exception&) {
        if (self && alive(exchange))
            error(exchange, 502, QStringLiteral("source"));
    }
}

Rpc::Task<void> Api::openAlbum(QPointer<Exchange> exchange, Handles::Item item)
{
    const QPointer<Api> self(this);
    auto* client = core_.sourceManager().client(item.sourceId);
    if (!client || !client->available()
        || !core_.trackActions().supportsBrowse(item.sourceId, QStringLiteral("albums"))) {
        error(exchange, 502, QStringLiteral("source"));
        co_return;
    }
    try {
        const ListTracksParams params { item.album.id, std::nullopt };
        const auto result = co_await Rpc::catalogListTracks(*client, params);
        if (!self || !alive(exchange))
            co_return;
        const Playlist& release = result.playlist && isAlbum(*result.playlist) && result.playlist->id == item.album.id
            ? *result.playlist
            : item.album;
        QJsonObject object {
            { QStringLiteral("album"), album(item.sourceId, release) },
            { QStringLiteral("tracks"), tracks(item.sourceId, result.tracks) },
            { QStringLiteral("more"), result.nextCursor.has_value() },
        };
        if (release.description)
            object.insert(QStringLiteral("description"), *release.description);
        json(exchange, object);
    } catch (const std::exception&) {
        if (self && alive(exchange))
            error(exchange, 502, QStringLiteral("source"));
    }
}

void Api::cover(Exchange* exchange, const Handles::Item& item)
{
    using FileSize = Covers::CoverArtCache::FileSize;
    auto& cache = core_.coverArtCache();
    const QString url = item.id;
    const FileSize size = exchange->request().query.queryItemValue(QStringLiteral("size")) == QStringLiteral("large")
        ? FileSize::Large
        : FileSize::Normal;
    const QString local = cache.localFile(url, size);
    if (!local.isEmpty()) {
        sendCover(exchange, local);
        return;
    }
    // The exchange owns the wait. Closing the connection cancels both the
    // timeout and the subscription even if the cache never emits pixmapReady.
    auto* timeout = new QTimer(exchange);
    timeout->setSingleShot(true);
    connect(exchange, &Exchange::closed, timeout, &QObject::deleteLater);
    connect(timeout, &QTimer::timeout, exchange, [exchange] { error(exchange, 404, QStringLiteral("not_found")); });
    connect(&cache, &Covers::CoverArtCache::pixmapReady, timeout,
        [exchange, timeout, &cache, url, size](const QString& ready) {
            if (ready != url || !exchange->isOpen())
                return;
            const QString file = cache.localFile(url, size);
            if (file.isEmpty())
                return;
            timeout->stop();
            sendCover(exchange, file);
        });
    timeout->start(kCoverTimeoutMs);
}

void Api::handle(Exchange* exchange)
{
    const Request& request = exchange->request();
    const QString& path = request.path;
    if (!path.startsWith(QStringLiteral("/api/"))) {
        servePage(exchange, hosts_);
        return;
    }
    const bool texts = path == QStringLiteral("/api/texts");
    const bool hello = path == QStringLiteral("/api/hello");
    const Headers cors = hello ? helloHeaders(request, hosts_) : Headers();
    if (hello && request.method == "OPTIONS" && cors.size() > 1) {
        noContent(exchange, cors);
        return;
    }
    if (!texts) {
        if (!authorizes(request.headers.value("authorization"), key_)) {
            error(exchange, 401, QStringLiteral("key"), cors);
            return;
        }
        const QString host = request.local.toString() + QLatin1Char(':') + QString::number(request.localPort);
        if (!reachedHosts_.contains(host)) {
            reachedHosts_.insert(host);
            const QPointer<Api> self(this);
            const QPointer<Exchange> pending(exchange);
            emit reachedBy(host);
            if (!self || !alive(pending))
                return;
        }
    }

    if (kActions.contains(path)) {
        if (request.method != "POST") {
            error(exchange, 405, QStringLiteral("method"));
            return;
        }
        const auto body = QJsonDocument::fromJson(request.body);
        const QPointer<Exchange> pending(exchange);
        const int status = body.isObject() ? action(path, body.object()) : 400;
        if (!alive(pending))
            return;
        switch (status) {
            case 204:
                noContent(exchange);
                break;
            case 409:
                error(exchange, status, QStringLiteral("conflict"));
                break;
            case 410:
                error(exchange, status, QStringLiteral("gone"));
                break;
            default:
                error(exchange, status, QStringLiteral("request"));
                break;
        }
        return;
    }

    const QString artistPath = QStringLiteral("/api/artist/");
    const QString albumPath = QStringLiteral("/api/album/");
    const QString coverPath = QStringLiteral("/api/cover/");
    const bool artist = path.startsWith(artistPath);
    const bool album = path.startsWith(albumPath);
    const bool cover = path.startsWith(coverPath);
    const bool events = path == QStringLiteral("/api/events");
    const bool queue = path == QStringLiteral("/api/queue");
    const bool search = path == QStringLiteral("/api/search");
    if (!(texts || hello || events || queue || search || artist || album || cover)) {
        error(exchange, 404, QStringLiteral("not_found"));
    } else if (request.method != "GET" || exchange->isHeadRequest()) {
        error(exchange, 405, QStringLiteral("method"), cors);
    } else if (texts) {
        json(exchange, translatedTexts(request.headers.value("accept-language")));
    } else if (hello) {
        json(exchange,
            { { QStringLiteral("name"), QStringLiteral("CloudMus") },
                { QStringLiteral("hosts"), QJsonArray::fromStringList(hosts_) } },
            200, cors);
    } else if (events) {
        openEvents(exchange);
    } else if (queue) {
        const auto offset = pageArgument(request.query, QStringLiteral("offset"), 0);
        const auto limit = pageArgument(request.query, QStringLiteral("limit"), 100);
        if (offset && limit) {
            checkQueueHead();
            json(exchange, queuePage(*offset, qMin(qsizetype(200), *limit)));
        } else {
            error(exchange, 400, QStringLiteral("request"));
        }
    } else if (search) {
        this->search(exchange);
    } else {
        const auto kind = artist ? Kind::Artist : (album ? Kind::Album : Kind::Cover);
        const QString prefix = artist ? artistPath : (album ? albumPath : coverPath);
        const QString handle = path.mid(prefix.size());
        if (handle.isEmpty() || handle.contains(QLatin1Char('/'))) {
            error(exchange, 404, QStringLiteral("not_found"));
        } else if (const auto item = handles_.find(handle, kind)) {
            if (artist)
                openArtist(exchange, *item).detach();
            else if (album)
                openAlbum(exchange, *item).detach();
            else
                this->cover(exchange, *item);
        } else {
            error(exchange, 410, QStringLiteral("gone"));
        }
    }
}

} // namespace WebRemote
