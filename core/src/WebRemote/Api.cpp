#include "Api.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QXmlStreamReader>

#include <algorithm>
#include <limits>

#include "AlbumAbout.h"
#include "Core.h"
#include "Guests.h"
#include "Key.h"
#include "OpenArtist.h"
#include "PcmDecoder.h"
#include "RpcMethods.h"
#include "Texts.h"
#include "TrackFetch.h"

namespace WebRemote {
namespace {

using Headers = QList<QPair<QByteArray, QByteArray>>;
using Kind = Handles::Item::Kind;
using Playback::RepeatMode;

constexpr int kPositionIntervalMs = 5000;
// How long after the last sound or request the remote rests. Long enough for a
// break, short enough for a page forgotten overnight to cost nothing.
constexpr int kRestAfterMs = 10 * 60 * 1000;
constexpr int kCoverTimeoutMs = 20000;
constexpr int kMaxTelemetryBytes = 8 * 1024;
constexpr int kQualityTimeoutMs = 1000;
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

QJsonArray linkRows(const QList<ArtistLink>& links)
{
    QJsonArray rows;
    for (const ArtistLink& link : links) {
        rows.append(QJsonObject { { QStringLiteral("title"), link.title }, { QStringLiteral("url"), link.url },
            { QStringLiteral("kind"), link.kind } });
    }
    return rows;
}

void insertAbout(QJsonObject& object, const Playlist& album)
{
    const ViewModel::AlbumAbout about = ViewModel::albumAbout(album);
    if (!about.description.isEmpty())
        object.insert(QStringLiteral("description"), about.description);
    if (!about.links.isEmpty())
        object.insert(QStringLiteral("links"), linkRows(about.links));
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
    if (folder == u"/sync" && path.endsWith(QStringLiteral(".js")))
        return "text/javascript; charset=utf-8";
    if (folder == u"/fonts" && path.endsWith(QStringLiteral(".ttf")))
        return "font/ttf";
    if (folder == u"/icons" && path.endsWith(QStringLiteral(".svg")))
        return "image/svg+xml";
    return { };
}

QByteArray policy(const QStringList& hosts)
{
    QByteArray result = "default-src 'none'; script-src 'self'; style-src 'self'; font-src 'self'; "
                        "img-src 'self' blob:; media-src blob:; connect-src 'self'";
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
            headers.emplaceBack("Access-Control-Allow-Headers", "Authorization, X-CloudMus-Client");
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

QByteArray sourceIconType(const QByteArray& bytes)
{
    if (imageType(bytes) == "image/png")
        return "image/png";
    QXmlStreamReader xml(bytes);
    if (!xml.readNextStartElement() || xml.name() != u"svg" || xml.namespaceUri() != u"http://www.w3.org/2000/svg")
        return { };
    while (!xml.atEnd())
        xml.readNext();
    return xml.hasError() ? QByteArray() : QByteArray("image/svg+xml");
}

struct SourceIcon {
    QByteArray bytes;
    QByteArray type;
};

SourceIcon readSourceIcon(const QString& path)
{
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly))
        return { };
    QByteArray bytes = file.readAll();
    const QByteArray type = sourceIconType(bytes);
    return { std::move(bytes), type };
}

QString formatSeekTime(qint64 ms)
{
    const qint64 totalSec = qMax<qint64>(0, (ms + 500) / 1000);
    const qint64 hours = totalSec / 3600;
    const qint64 minutes = (totalSec / 60) % 60;
    const qint64 seconds = totalSec % 60;
    if (hours > 0) {
        return QStringLiteral("%1:%2:%3")
            .arg(hours)
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(seconds, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2").arg(minutes).arg(seconds, 2, 10, QLatin1Char('0'));
}

} // namespace

Api::Api(App::Core& core, QObject* parent)
    : QObject(parent)
    , core_(core)
    , speakers_(core.playback().audioPlayer())
    , playerThrottle_(50, [this] { sendPlayer(); })
    , queueUpdate_(0, [this] {
        if (!streams_.isEmpty())
            broadcast("queue", queueSummary());
    })
{
    connect(&speakers_, &Speakers::membersChanged, this, &Api::speakerMembersChanged);
    // The volume the remote shows is another one then (VolumeControl).
    connect(&speakers_, &Speakers::membersChanged, this, [this] {
        if (volume_.level)
            playerThrottle_.trigger();
    });
    connect(&speakers_, &Speakers::loadsChanged, this, &Api::speakerLoadsChanged);
    connect(&speakers_, &Speakers::calibrationChanged, this, &Api::calibrationChanged);
    connect(&speakers_.syncCheck(), &SyncCheck::statusChanged, this, &Api::syncCheckChanged);
    connect(&speakers_.syncCheck(), &SyncCheck::levelChanged, this, &Api::syncCheckLevelChanged);
    connect(&speakers_, &Speakers::testedChanged, this, &Api::testedSpeakersChanged);
    restTimer_.setSingleShot(true);
    restTimer_.setInterval(kRestAfterMs);
    connect(&restTimer_, &QTimer::timeout, this, [this] { setResting(true); });
    speakers_.setFormat(core_.settings().webRemoteSpeakerFormat());
    speakers_.setOwnTrim(core_.settings().webRemoteSpeakerTrim());
    connect(&speakers_, &Speakers::ownTrimChanged, this, [this](int percent) {
        core_.settings().setWebRemoteSpeakerTrim(percent);
    });
    connect(this, &Api::guestsChanged, this, &Api::speakerMembersChanged);
    connect(&speakers_, &Speakers::changed, this, [this](const QString& client, const QJsonObject& state) {
        const qsizetype index = findGuest(client);
        if (index < 0)
            return;
        const auto streams = guests_[index].streams;
        for (const auto& stream : streams) {
            if (alive(stream))
                sendEvent(stream, "speaker", state);
        }
    });
    auto& nowPlaying = core_.nowPlaying();
    auto& playback = core_.playback();
    const auto playerChanged = [this] { playerThrottle_.trigger(); };
    const auto immediatePlayer = [this] {
        playerThrottle_.cancel();
        playerThrottle_.trigger();
    };
    connect(&nowPlaying, &ViewModel::NowPlaying::trackChanged, this, immediatePlayer);
    connect(&nowPlaying, &ViewModel::NowPlaying::playingChanged, this, playerChanged);
    connect(&nowPlaying, &ViewModel::NowPlaying::playingChanged, this, &Api::stayAwake);
    connect(&nowPlaying, &ViewModel::NowPlaying::loadingChanged, this, playerChanged);
    connect(&nowPlaying, &ViewModel::NowPlaying::playModesChanged, this, playerChanged);
    connect(&nowPlaying, &ViewModel::NowPlaying::volumeChanged, this, playerChanged);
    connect(&playback.audioPlayer(), &Playback::AudioPlayer::volumeChanged, this, [this](int percent) {
        speakers_.setMasterVolume(percent);
    });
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
    stayAwake();
}

void Api::stayAwake()
{
    setResting(false);
    if (core_.nowPlaying().playing())
        restTimer_.stop();
    else
        restTimer_.start();
}

void Api::setRestAfter(int ms)
{
    restTimer_.setInterval(ms);
    stayAwake();
}

void Api::setResting(bool resting)
{
    if (std::exchange(resting_, resting) == resting)
        return;
    speakers_.setResting(resting);
    emit restingChanged();
}

void Api::testSpeaker(const QString& clientId)
{
    stayAwake();
    speakers_.test(clientId);
}

void Api::startCalibration(const QString& microphone)
{
    stayAwake();
    speakers_.startCalibration(microphone);
}

QVariantList Api::speakerMembers() const
{
    auto rows = speakers_.members();
    for (qsizetype i = 1; i < rows.size(); ++i) {
        auto row = rows[i].toMap();
        if (const auto guest = findGuest(row.value("id").toString()); guest >= 0)
            row.insert("emoji", guests_[guest].emoji);
        rows[i] = row;
    }
    return rows;
}

void Api::setGuestSpeaker(const QString& clientId, const QJsonObject& settings)
{
    if (speakers_.contains(clientId))
        speakers_.configure(clientId, settings, true);
}

void Api::setGuestIsSpeaker(const QString& clientId, bool on)
{
    if (!on) {
        speakers_.leave(clientId);
        return;
    }
    const qsizetype index = findGuest(clientId);
    if (index < 0 || !speakers_.allowed() || speakers_.contains(clientId))
        return;
    // One page only: with two open, the device would play it twice.
    const auto streams = guests_[index].streams;
    for (auto stream = streams.crbegin(); stream != streams.crend(); ++stream) {
        if (alive(*stream)) {
            sendEvent(*stream, "speaker-ask", {});
            return;
        }
    }
}

void Api::setKey(const QString& key)
{
    if (key_ == key)
        return;
    key_ = key;
    speakers_.clear();
    reachedHosts_.clear();
    disconnectedIds_.clear();
}

void Api::setVolumeControl(VolumeControl control)
{
    volume_ = std::move(control);
    volumeChanged();
}

void Api::setPlayerVolume(int percent)
{
    if (systemVolume() >= 0) {
        volume_.set(percent);
        volumeChanged();
    } else {
        core_.nowPlaying().setVolume(percent);
    }
}

void Api::volumeChanged()
{
    playerThrottle_.trigger();
}

int Api::clients() const { return int(guests_.size()); }

QList<GuestInfo> Api::connectedGuests() const
{
    QList<GuestInfo> result;
    result.reserve(guests_.size());
    for (const GuestSession& guest : guests_)
        result.append({ guest.id, guest.emoji, guest.peerIp });
    return result;
}

void Api::setBlockedGuests(const QList<Config::BlockedRemoteGuest>& guests)
{
    if (blocked_ == guests)
        return;
    blocked_ = guests;
    emit blockedGuestsChanged();
}

bool Api::isBlocked(const QString& clientId, const QString& peerIp) const
{
    for (const Config::BlockedRemoteGuest& entry : blocked_) {
        if (!clientId.isEmpty() && !entry.clientId.isEmpty() && entry.clientId == clientId)
            return true;
        if (!peerIp.isEmpty() && !entry.peerIp.isEmpty() && entry.peerIp == peerIp)
            return true;
    }
    return false;
}

qsizetype Api::findGuest(const QString& clientId) const
{
    for (qsizetype i = 0; i < guests_.size(); ++i) {
        if (guests_[i].id == clientId)
            return i;
    }
    return -1;
}

void Api::disconnectGuest(const QString& clientId)
{
    const qsizetype index = findGuest(clientId);
    if (index < 0)
        return;
    disconnectedIds_.insert(clientId);
    const auto streams = guests_[index].streams;
    guests_.removeAt(index);
    const bool wasSpeaker = speakers_.contains(clientId);
    speakers_.leave(clientId);
    for (const auto& stream : streams)
        streams_.removeOne(stream);
    emit clientsChanged();
    emit guestsChanged();
    for (const auto& stream : streams) {
        if (alive(stream)) {
            if (wasSpeaker)
                sendEvent(stream, "speaker", { { "on", false } });
            if (!alive(stream))
                continue;
            sendEvent(stream, "kicked", { { QStringLiteral("reason"), QStringLiteral("disconnected") } });
            stream->closeGracefully();
        }
    }
}

void Api::blockGuest(const QString& clientId)
{
    const qsizetype index = findGuest(clientId);
    if (index < 0)
        return;
    const QString peerIp = guests_[index].peerIp;
    const QString emoji = guests_[index].emoji;

    if (!isBlocked(clientId, peerIp)) {
        blocked_.append({ newKey(), clientId, peerIp, emoji });
    }
    disconnectedIds_.remove(clientId);

    QList<QPointer<Exchange>> kickedStreams;
    QList<QPointer<Exchange>> speakerStreams;
    bool guestsRemoved = false;
    for (qsizetype i = guests_.size() - 1; i >= 0; --i) {
        const bool sameClient = guests_[i].id == clientId;
        const bool sameIp = !peerIp.isEmpty() && guests_[i].peerIp == peerIp;
        if (sameClient || sameIp) {
            for (const auto& stream : guests_[i].streams) {
                streams_.removeOne(stream);
                kickedStreams.append(stream);
            }
            const QString id = guests_[i].id;
            if (speakers_.contains(id))
                speakerStreams.append(guests_[i].streams);
            guests_.removeAt(i);
            speakers_.leave(id);
            guestsRemoved = true;
        }
    }

    if (guestsRemoved) {
        emit clientsChanged();
        emit guestsChanged();
    }
    emit blockedGuestsChanged();

    for (const auto& stream : kickedStreams) {
        if (alive(stream)) {
            if (speakerStreams.contains(stream))
                sendEvent(stream, "speaker", { { "on", false } });
            if (!alive(stream))
                continue;
            sendEvent(stream, "kicked", { { QStringLiteral("reason"), QStringLiteral("blocked") } });
            stream->closeGracefully();
        }
    }
}

void Api::unblockGuest(const QString& blockId)
{
    for (qsizetype i = 0; i < blocked_.size(); ++i) {
        if (blocked_[i].id == blockId) {
            if (!blocked_[i].clientId.isEmpty())
                disconnectedIds_.remove(blocked_[i].clientId);
            blocked_.removeAt(i);
            emit blockedGuestsChanged();
            return;
        }
    }
}

void Api::openEvents(Exchange* exchange, const QString& clientId, const QString& peerIp)
{
    const QPointer<Exchange> stream(exchange);
    exchange->startEvents({ { "Cache-Control", "no-store" } });
    if (!stream || !stream->isStreaming())
        return;
    if (streams_.isEmpty())
        lastPlayerEvent_.start();
    streams_.append(stream);

    const QString requestedAnimal
        = exchange->request().query.queryItemValue(QStringLiteral("animal"), QUrl::FullyDecoded);
    QString emoji;
    if (isAllowedAnimal(requestedAnimal)) {
        emoji = requestedAnimal;
        guestEmojis_.insert(clientId, emoji);
    } else if (const auto remembered = guestEmojis_.constFind(clientId); remembered != guestEmojis_.cend()) {
        emoji = *remembered;
    } else {
        emoji = fallbackAnimal(clientId);
    }

    const qsizetype existing = findGuest(clientId);
    const bool newGuest = existing < 0;
    bool emojiChanged = false;
    if (newGuest) {
        guests_.append({ clientId, emoji, peerIp, { stream } });
    } else {
        auto& guest = guests_[existing];
        guest.streams.append(stream);
        if (!peerIp.isEmpty())
            guest.peerIp = peerIp;
        if (guest.emoji != emoji) {
            guest.emoji = emoji;
            emojiChanged = true;
        }
    }

    connect(exchange, &Exchange::closed, this, [this, clientId, stream] { removeStream(clientId, stream); });

    const QPointer<Api> self(this);
    if (newGuest) {
        emit clientsChanged();
        if (self)
            emit guestsChanged();
    } else if (emojiChanged) {
        emit guestsChanged();
    }
    if (!self || !alive(stream))
        return;
    sendEvent(exchange, "player", player());
    if (self && alive(stream))
        sendEvent(exchange, "queue", queueSummary());
    if (self && alive(stream) && speakers_.contains(clientId))
        sendEvent(exchange, "speaker", speakers_.state(clientId));
}

void Api::removeStream(const QString& clientId, const QPointer<Exchange>& stream)
{
    streams_.removeOne(stream);
    const qsizetype index = findGuest(clientId);
    if (index < 0)
        return;
    auto& guest = guests_[index];
    guest.streams.removeOne(stream);
    guest.streams.removeIf([](const QPointer<Exchange>& candidate) { return candidate.isNull(); });
    if (guest.streams.isEmpty()) {
        guests_.removeAt(index);
        speakers_.leave(clientId);
        emit clientsChanged();
        emit guestsChanged();
    }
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
    // Before anything plays, the saved row marks the place (a restored queue has no head yet).
    const int row = index < 0 ? core_.activePlaylist().savedRow() : -1;
    if (headUid_ != uid || savedRow_ != row) {
        headUid_ = uid;
        savedRow_ = row;
        queueChanged();
    }
}

int Api::systemVolume() const
{
    return volume_.level && volume_.set && !speakers_.playing() ? volume_.level() : -1;
}

int Api::playerVolume() const
{
    const int volume = systemVolume();
    return volume >= 0 ? volume : core_.nowPlaying().volume();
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
        { QStringLiteral("speakers"), speakers_.allowed() },
    };
    if (nowPlaying.hasTrack())
        object.insert(QStringLiteral("track"), track(nowPlaying.sourceId(), nowPlaying.track()));
    object.insert(QStringLiteral("volume"), playerVolume());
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
            editable && playback.playOrderHead() >= 0
                ? core_.activePlaylist().rowForQueueIndex(playback.playOrderHead())
                : core_.activePlaylist().savedRow() },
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
        { QStringLiteral("current"), editable && head >= 0 ? order.indexOf(head) : core_.activePlaylist().savedRow() },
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

QString Api::sourceHandle(const QString& sourceId)
{
    return handles_.add({ .kind = Kind::Source, .sourceId = sourceId });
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
        { QStringLiteral("sourceId"), sourceHandle(sourceId) },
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
    QJsonObject object { { QStringLiteral("name"), name }, { QStringLiteral("source"), sourceName(sourceId) },
        { QStringLiteral("sourceId"), sourceHandle(sourceId) } };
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
        { QStringLiteral("sourceId"), sourceHandle(sourceId) },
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

int Api::action(const QString& path, const QJsonObject& body, QString& activityText)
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
                    activityText = tr("Play");
                    break;
                case Action::Pause:
                    nowPlaying.pause();
                    activityText = tr("Pause");
                    break;
                case Action::Next:
                    nowPlaying.next();
                    activityText = tr("Next track");
                    break;
                case Action::Previous:
                    nowPlaying.previous();
                    activityText = tr("Previous track");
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
            activityText = tr("Seeked to %1").arg(formatSeekTime(*position));
            break;
        }
        case Action::Volume: {
            const auto volume = number(body, QStringLiteral("volume"), 0, 100);
            if (body.size() != 1 || !volume)
                return 400;
            setPlayerVolume(int(*volume));
            activityText = tr("Volume %1%").arg(*volume);
            break;
        }
        case Action::Shuffle: {
            const auto on = body.value(QStringLiteral("on"));
            if (body.size() != 1 || !on.isBool())
                return 400;
            nowPlaying.setShuffle(on.toBool());
            activityText = on.toBool() ? tr("Shuffle on") : tr("Shuffle off");
            break;
        }
        case Action::Repeat: {
            const auto mode = body.value(QStringLiteral("mode")).toString();
            if (body.size() != 1)
                return 400;
            if (mode == QStringLiteral("off")) {
                nowPlaying.setRepeatMode(RepeatMode::Off);
                activityText = tr("Repeat off");
            } else if (mode == QStringLiteral("all")) {
                nowPlaying.setRepeatMode(RepeatMode::All);
                activityText = tr("Repeat list");
            } else if (mode == QStringLiteral("one")) {
                nowPlaying.setRepeatMode(RepeatMode::One);
                activityText = tr("Repeat track");
            } else {
                return 400;
            }
            break;
        }
        case Action::PlayEntry: {
            if (body.size() != 1)
                return 400;
            if (const auto index = number(body, QStringLiteral("index"), 0, std::numeric_limits<int>::max())) {
                if (playback.hasQueue() || *index >= core_.activePlaylist().count())
                    return 409;
                const auto entries = core_.activePlaylist().entries();
                const QString title = *index < entries.size() ? entries[*index].track.title : QString();
                core_.activePlaylist().playRow(int(*index));
                activityText = title.isEmpty() ? tr("Play") : tr("Playing: %1").arg(title);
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
            const QString title = entry->track.title;
            playback.playAt(int(entry - queue.cbegin()));
            activityText = title.isEmpty() ? tr("Play") : tr("Playing: %1").arg(title);
            break;
        }
        case Action::Remove: {
            const auto uid = number(body, QStringLiteral("uid"), 1);
            if (body.size() != 1 || !uid)
                return 400;
            const auto& queue = playback.queue();
            const auto entry = std::find_if(queue.cbegin(), queue.cend(),
                [uid](const Playback::QueueEntry& candidate) { return candidate.uid == quint64(*uid); });
            const QString title = entry != queue.cend() ? entry->track.title : QString();
            if (!core_.activePlaylist().removeFromQueue(*uid))
                return 409;
            activityText = title.isEmpty() ? tr("Removed from queue") : tr("Removed: %1").arg(title);
            break;
        }
        case Action::Move: {
            const auto uid = number(body, QStringLiteral("uid"), 1);
            const auto before = number(body, QStringLiteral("before"));
            if (body.size() != 2 || !uid || !before)
                return 400;
            const auto& queue = playback.queue();
            const auto entry = std::find_if(queue.cbegin(), queue.cend(),
                [uid](const Playback::QueueEntry& candidate) { return candidate.uid == quint64(*uid); });
            const QString title = entry != queue.cend() ? entry->track.title : QString();
            if (!core_.activePlaylist().moveInQueue(*uid, *before))
                return 409;
            activityText = title.isEmpty() ? tr("Moved in queue") : tr("Moved: %1").arg(title);
            break;
        }
        case Action::Add: {
            const auto handle = body.value(QStringLiteral("track"));
            const QString where = body.value(QStringLiteral("where")).toString();
            if (body.size() != 2 || !handle.isString()
                || (where != QStringLiteral("now") && where != QStringLiteral("next")
                    && where != QStringLiteral("end")))
                return 400;
            const auto item = handles_.find(handle.toString(), Kind::Track);
            if (!item)
                return 410;
            const QString title = item->track.title;
            if (where == QStringLiteral("now")) {
                core_.trackActions().playNow(item->sourceId, item->track);
                activityText = title.isEmpty() ? tr("Play") : tr("Playing: %1").arg(title);
            } else if (where == QStringLiteral("next")) {
                core_.trackActions().playNext(item->sourceId, item->track);
                activityText = title.isEmpty() ? tr("Play next") : tr("Play next: %1").arg(title);
            } else {
                core_.trackActions().addToQueue(item->sourceId, item->track);
                activityText = title.isEmpty() ? tr("Added to queue") : tr("Added: %1").arg(title);
            }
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
    QJsonArray sources;
    qsizetype pending = 0;
};

void Api::search(Exchange* exchange)
{
    const auto& arguments = exchange->request().query;
    const QString query = arguments.queryItemValue(QStringLiteral("q"), QUrl::FullyDecoded).trimmed();
    QSet<QString> selected;
    for (const QString& handle : arguments.allQueryItemValues(QStringLiteral("source"), QUrl::FullyDecoded)) {
        const auto item = handles_.find(handle, Kind::Source);
        if (!item) {
            error(exchange, 410, QStringLiteral("gone"));
            return;
        }
        selected.insert(item->sourceId);
    }
    auto batch = std::make_shared<SearchBatch>();
    batch->exchange = exchange;
    for (const auto& source : core_.search().sources()) {
        batch->sources.append(QJsonObject {
            { QStringLiteral("id"), sourceHandle(source.id) },
            { QStringLiteral("name"), source.name },
            { QStringLiteral("hasIcon"), !readSourceIcon(source.iconPath).type.isEmpty() },
        });
        if (!query.isEmpty() && (selected.isEmpty() || selected.contains(source.id)))
            batch->answers.append({ source, std::nullopt });
    }
    if (batch->answers.isEmpty()) {
        json(exchange,
            {
                { QStringLiteral("artists"), QJsonArray() },
                { QStringLiteral("albums"), QJsonArray() },
                { QStringLiteral("tracks"), QJsonArray() },
                { QStringLiteral("failed"), QJsonArray() },
                { QStringLiteral("sources"), batch->sources },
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
            { QStringLiteral("sources"), batch->sources },
        });
}

void Api::openTrack(Exchange* exchange, const Handles::Item& item)
{
    auto& states = core_.trackStates();
    const Library::StreamQuality metadata {
        item.track.codec.value_or(QString()), item.track.bitrateKbps.value_or(0) };
    const auto qualityText = [&states, sourceId = item.sourceId, trackId = item.track.id, metadata] {
        const auto quality = states.state(sourceId, trackId).streamQuality.value_or(metadata);
        return Library::streamQualityText(quality, tr("%1 kbps"));
    };
    QJsonObject object = track(item.sourceId, item.track);
    if (item.track.webUrl && ViewModel::OpenArtist::isWebLink(*item.track.webUrl))
        object.insert(QStringLiteral("webUrl"), *item.track.webUrl);

    const auto send = [exchange, object = std::move(object)](const QString& quality) {
        if (!exchange->isOpen())
            return;
        auto details = object;
        if (!quality.isEmpty())
            details.insert(QStringLiteral("quality"), quality);
        json(exchange, details);
    };
    if (const QString quality = qualityText(); !quality.isEmpty()) {
        send(quality);
        return;
    }

    // A cached audio file can supply quality, but opening its details must
    // stay responsive when no probe can answer.
    auto* timeout = new QTimer(exchange);
    timeout->setSingleShot(true);
    connect(exchange, &Exchange::closed, timeout, &QObject::deleteLater);
    connect(timeout, &QTimer::timeout, this, [send] { send(QString()); });
    const auto qualityReady = [timeout, qualityText, send] {
        if (!timeout->isActive())
            return;
        if (const QString quality = qualityText(); !quality.isEmpty()) {
            timeout->stop();
            send(quality);
        }
    };
    connect(&states, &Library::TrackStates::changed, timeout,
        [qualityReady, sourceId = item.sourceId, trackId = item.track.id](const QString& source, const QString& id) {
            if (source == sourceId && id == trackId)
                qualityReady();
        });
    connect(&states, &Library::TrackStates::bulkChanged, timeout, qualityReady);
    timeout->start(kQualityTimeoutMs);
    states.requestStreamQuality(item.sourceId, item.track.id);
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
        object.insert(QStringLiteral("links"), linkRows(ViewModel::OpenArtist::webLinks(details.links)));
        if (details.webUrl && ViewModel::OpenArtist::isWebLink(*details.webUrl))
            object.insert(QStringLiteral("webUrl"), *details.webUrl);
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
        insertAbout(object, release);
        json(exchange, object);
    } catch (const std::exception&) {
        if (self && alive(exchange))
            error(exchange, 502, QStringLiteral("source"));
    }
}

void Api::savedAlbum(Exchange* exchange, const Handles::Item& item)
{
    const QPointer<Api> self(this);
    const QPointer<Exchange> pending(exchange);
    const auto entries = App::cachedTracks(
        core_.playlistTracks(), core_.trackStates(), core_.coverArtCache(), item.sourceId, item.album);
    if (!self || !alive(pending))
        return;
    if (!entries) {
        error(exchange, 404, QStringLiteral("not_found"));
        return;
    }
    QJsonArray rows;
    for (const auto& entry : *entries)
        rows.append(track(entry.sourceId, entry.track));
    QJsonObject object {
        { QStringLiteral("album"), album(item.sourceId, item.album) },
        { QStringLiteral("tracks"), rows },
        { QStringLiteral("more"), false },
        { QStringLiteral("saved"), true },
    };
    insertAbout(object, item.album);
    json(exchange, object);
}

void Api::sourceIcon(Exchange* exchange, const Handles::Item& item)
{
    const auto icon = readSourceIcon(core_.sources().iconPath(item.sourceId));
    if (icon.type.isEmpty()) {
        error(exchange, 404, QStringLiteral("not_found"));
        return;
    }
    // The SVG is a source's file and should only be usable as an image.
    exchange->respond({ 200, icon.type, icon.bytes,
        { { "Cache-Control", "no-store" }, { "Content-Security-Policy", "sandbox; default-src 'none'" } } });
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

void Api::setSpeakersAllowed(bool allowed)
{
    speakers_.setAllowed(allowed);
    playerThrottle_.trigger(); // open pages show or hide the button
}

void Api::handleSpeaker(Exchange* exchange, const QString& clientId)
{
    const auto& request = exchange->request();
    const bool configure = request.path == QStringLiteral("/api/speaker");
    const bool calibrate = request.path == QStringLiteral("/api/speaker/calibrate");
    const bool telemetry = request.path == QStringLiteral("/api/speaker/telemetry");
    const bool pace = request.path == QStringLiteral("/api/speaker/pace");
    const bool time = request.path == QStringLiteral("/api/time");
    if (request.method != (configure || calibrate || telemetry || pace ? "POST" : "GET") || exchange->isHeadRequest()) {
        error(exchange, 405, QStringLiteral("method"));
    } else if (clientId.isEmpty()) {
        error(exchange, 400, QStringLiteral("request"));
    } else if (time) {
        json(exchange, {
            { "serverReceive", steadyMilliseconds(request.receivedAt) },
            { "serverSend", steadyMilliseconds(Playback::SoundTimeline::Clock::now()) },
        });
    } else if (!speakers_.allowed()) {
        error(exchange, 403, QStringLiteral("speakers_off"));
    } else if (configure) {
        const auto body = QJsonDocument::fromJson(request.body);
        const QPointer<Exchange> pending(exchange);
        // Asked to play, the page may not start the sound by itself.
        if (body.isObject() && body.object() == QJsonObject { { "waiting", true } }) {
            noContent(exchange);
            if (const qsizetype index = findGuest(clientId); index >= 0) {
                const auto guest = guests_[index];
                emit guestActivity(guest.id, guest.emoji,
                    QCoreApplication::translate("WebRemote", "Tap “Play on this device” on its screen"));
            }
            return;
        }
        const bool accepted = body.isObject() && speakers_.configure(clientId, body.object(), findGuest(clientId) >= 0);
        if (!alive(pending))
            return;
        if (accepted)
            noContent(exchange);
        else
            error(exchange, 400, QStringLiteral("request"));
    } else if (!speakers_.contains(clientId)) {
        error(exchange, 403, QStringLiteral("speaker"));
    } else if (telemetry) {
        const auto body = QJsonDocument::fromJson(request.body);
        if (!body.isObject() || request.body.size() > kMaxTelemetryBytes)
            error(exchange, 400, QStringLiteral("request"));
        else if (!speakers_.logTelemetry(clientId, body.object()))
            error(exchange, 429, QStringLiteral("telemetry"));
        else
            noContent(exchange);
    } else if (pace) {
        const auto body = QJsonDocument::fromJson(request.body);
        if (request.body.size() > kMaxTelemetryBytes || !speakers_.syncCheck().addPace(clientId, body.object()))
            error(exchange, 400, QStringLiteral("request"));
        else
            noContent(exchange);
    } else if (calibrate) {
        // It turns the owner's microphone on, so a guest may only repeat a
        // measurement of the owner's that asked for this guest's volume.
        if (!speakers_.tooQuiet(clientId)) {
            error(exchange, 403, QStringLiteral("speaker"));
            return;
        }
        const QPointer<Exchange> pending(exchange);
        emit calibrationRequested();
        if (!alive(pending))
            return;
        if (calibration().value(QStringLiteral("state")) == QLatin1String("running"))
            noContent(exchange);
        else
            error(exchange, 503, calibration().value(QStringLiteral("error")).toString());
    } else {
        const bool explicitFormat = request.query.hasQueryItem(QStringLiteral("format"));
        const auto* format = explicitFormat
            ? soundFormat(request.query.queryItemValue(QStringLiteral("format"), QUrl::FullyDecoded))
            : &soundFormat(SoundFormat::Pcm);
        if (!format) {
            error(exchange, 415, QStringLiteral("format"));
            return;
        }
        const auto from = pageArgument(request.query, QStringLiteral("from"), -1);
        if (!from || *from < 0 || (format->chunk && *from % format->chunk)) {
            error(exchange, 400, QStringLiteral("request"));
            return;
        }
        const auto argument = [&](const QString& key) -> std::optional<qint64> {
            const auto value = pageArgument(request.query, key, -1);
            return value && *value >= 0 ? std::optional<qint64>(*value) : std::nullopt;
        };
        // The three about the last request count only together.
        const auto took = argument(QStringLiteral("took"));
        const auto got = argument(QStringLiteral("got"));
        const auto size = argument(QStringLiteral("size"));
        const auto buffer = argument(QStringLiteral("buffer"));
        const auto misses = argument(QStringLiteral("misses"));
        if (buffer && misses) {
            const bool delivered = took && got && size;
            speakers_.report(clientId,
                { delivered ? std::optional(int(*took)) : std::nullopt, delivered ? *got : 0, delivered ? *size : 0,
                    int(*buffer), *misses });
        }
        const QString handle = request.path.mid(QStringLiteral("/api/sound/").size());
        if (format->format == SoundFormat::Pcm) {
            const auto frames = argument(QStringLiteral("frames"));
            if (!frames || *frames > Playback::PcmDecoder::sampleRate) {
                error(exchange, 400, QStringLiteral("request"));
                return;
            }
            if (auto body = speakers_.sound(clientId, handle, *from, *frames))
                exchange->respond({ 200, "application/octet-stream", std::move(*body) });
            else
                error(exchange, 410, QStringLiteral("gone"));
            return;
        }
        const QByteArray type = format->format == SoundFormat::Opus ? "audio/ogg" : "audio/flac";
        speakers_.compressedSound(clientId, handle, *from, *format,
            [pending = QPointer<Exchange>(exchange), type](
                Speakers::SoundStatus status, const QByteArray& bytes, int validFrames) {
                if (!alive(pending))
                    return;
                switch (status) {
                    case Speakers::SoundStatus::Ready:
                        pending->respond(
                            { 200, type, bytes, { { "X-Sound-Frames", QByteArray::number(validFrames) } } });
                        break;
                    case Speakers::SoundStatus::Gone:
                        error(pending, 410, QStringLiteral("gone"));
                        break;
                    case Speakers::SoundStatus::Left:
                        error(pending, 403, QStringLiteral("speaker"));
                        break;
                    case Speakers::SoundStatus::Failed:
                        error(pending, 500, QStringLiteral("sound"));
                        break;
                }
            });
    }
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
    QString clientId;
    const QString peerIp = normalizePeerIp(request.peer);
    if (!texts) {
        if (!authorizes(request.headers.value("authorization"), key_)) {
            error(exchange, 401, QStringLiteral("key"), cors);
            return;
        }
        const QByteArray rawClient = request.headers.value("x-cloudmus-client").trimmed();
        if (isValidClientId(rawClient))
            clientId = QString::fromLatin1(rawClient);
        if (isBlocked(clientId, peerIp)) {
            error(exchange, 403, QStringLiteral("blocked"), cors);
            return;
        }
        const bool isEvents = path == QStringLiteral("/api/events");
        const bool manualReconnect
            = isEvents && request.query.queryItemValue(QStringLiteral("manual")) == QStringLiteral("1");
        if (!clientId.isEmpty() && disconnectedIds_.contains(clientId)) {
            if (manualReconnect) {
                disconnectedIds_.remove(clientId);
            } else {
                error(exchange, 403, QStringLiteral("disconnected"), cors);
                return;
            }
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

    if (path == QStringLiteral("/api/time") || path == QStringLiteral("/api/speaker")
        || path == QStringLiteral("/api/speaker/calibrate") || path == QStringLiteral("/api/speaker/telemetry")
        || path == QStringLiteral("/api/speaker/pace") || path.startsWith(QStringLiteral("/api/sound/"))) {
        handleSpeaker(exchange, clientId);
        return;
    }

    if (path == QStringLiteral("/api/guest")) {
        if (request.method != "POST") {
            error(exchange, 405, QStringLiteral("method"));
            return;
        }
        const auto body = QJsonDocument::fromJson(request.body);
        const QString animal = body.isObject() ? body.object().value(QStringLiteral("animal")).toString() : QString();
        if (clientId.isEmpty() || !body.isObject() || body.object().size() != 1 || !isAllowedAnimal(animal)) {
            error(exchange, 400, QStringLiteral("request"));
            return;
        }
        guestEmojis_.insert(clientId, animal);
        const qsizetype index = findGuest(clientId);
        if (index >= 0 && guests_[index].emoji != animal) {
            guests_[index].emoji = animal;
            emit guestsChanged();
        }
        noContent(exchange);
        return;
    }

    if (kActions.contains(path)) {
        if (request.method != "POST") {
            error(exchange, 405, QStringLiteral("method"));
            return;
        }
        stayAwake();
        const auto body = QJsonDocument::fromJson(request.body);
        const QPointer<Api> self(this);
        const QPointer<Exchange> pending(exchange);
        QString activityText;
        const int status = body.isObject() ? action(path, body.object(), activityText) : 400;
        if (!self || !alive(pending))
            return;
        switch (status) {
            case 204:
                noContent(exchange);
                if (!activityText.isEmpty() && !clientId.isEmpty()) {
                    const qsizetype index = findGuest(clientId);
                    if (index >= 0)
                        emit guestActivity(guests_[index].id, guests_[index].emoji, activityText);
                }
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

    static const QHash<QString, Kind> itemPaths {
        { QStringLiteral("/api/artist/"), Kind::Artist },
        { QStringLiteral("/api/album/"), Kind::Album },
        { QStringLiteral("/api/cover/"), Kind::Cover },
        { QStringLiteral("/api/track/"), Kind::Track },
        { QStringLiteral("/api/source-icon/"), Kind::Source },
    };
    const QString prefix = path.left(path.lastIndexOf(QLatin1Char('/')) + 1);
    const auto kind = itemPaths.constFind(prefix);
    const bool events = path == QStringLiteral("/api/events");
    const bool queue = path == QStringLiteral("/api/queue");
    const bool search = path == QStringLiteral("/api/search");
    if (!(texts || hello || events || queue || search || kind != itemPaths.cend())) {
        error(exchange, 404, QStringLiteral("not_found"));
    } else if (request.method != "GET" || exchange->isHeadRequest()) {
        error(exchange, 405, QStringLiteral("method"), cors);
    } else if (texts) {
        json(exchange, translatedTexts(request.headers.value("accept-language")));
    } else if (hello) {
        json(exchange,
            { { QStringLiteral("name"), QStringLiteral("CloudMus") },
                { QStringLiteral("hosts"), QJsonArray::fromStringList(hosts_) },
                { QStringLiteral("animals"), QJsonArray::fromStringList(animalEmojis()) } },
            200, cors);
    } else if (events) {
        const QString effectiveId = clientId.isEmpty() ? QStringLiteral("anon-%1").arg(nextAnonymousId_++) : clientId;
        openEvents(exchange, effectiveId, peerIp);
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
        stayAwake();
        this->search(exchange);
    } else {
        const QString handle = path.mid(prefix.size());
        if (handle.isEmpty()) {
            error(exchange, 404, QStringLiteral("not_found"));
        } else if (const auto item = handles_.find(handle, *kind)) {
            switch (*kind) {
                case Kind::Artist:
                    openArtist(exchange, *item).detach();
                    break;
                case Kind::Album:
                    if (request.query.queryItemValue(QStringLiteral("saved")) == QStringLiteral("1"))
                        savedAlbum(exchange, *item);
                    else
                        openAlbum(exchange, *item).detach();
                    break;
                case Kind::Cover:
                    cover(exchange, *item);
                    break;
                case Kind::Track:
                    openTrack(exchange, *item);
                    break;
                case Kind::Source:
                    sourceIcon(exchange, *item);
                    break;
            }
        } else {
            error(exchange, 410, QStringLiteral("gone"));
        }
    }
}

} // namespace WebRemote
