#include "ActivePlaylist.h"

#include <algorithm>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSet>
#include <QTimer>
#include <QUrl>

#include "CoverArtCache.h"
#include "Messages.h"
#include "PlaybackHistory.h"
#include "PlaylistEditing.h"
#include "Preloader.h"
#include "ProtocolParseError.h"
#include "RpcClient.h"
#include "RpcMethods.h"
#include "SourceManager.h"
#include "Sources.h"
#include "TrackFetch.h"
#include "TrackStates.h"

namespace ViewModel {

namespace {
Q_LOGGING_CATEGORY(lcActivePlaylist, "cloudmus.viewmodel.activeplaylist")

// What a process killed without notice loses of where it was.
constexpr int kPositionSaveIntervalMs = 3000;

QString cachedTracksPath(const Config::Settings& settings)
{
    return QFileInfo(settings.filePath()).absolutePath() + QStringLiteral("/active-playlist.json");
}
}

ActivePlaylist::ActivePlaylist(Playback::PlaybackController& playback, Rpc::SourceManager& sourceManager,
    Library::TrackStates& trackStates, Covers::CoverArtCache& coverArtCache, History::PlaybackHistory& history,
    Config::Settings& settings, Sources& sources, App::PlaylistEditing& playlistEditing, Messages& messages,
    const App::PlaylistTrackCache& playlistTracks, QObject* parent)
    : QObject(parent)
    , playback_(playback)
    , sourceManager_(sourceManager)
    , trackStates_(trackStates)
    , coverArtCache_(coverArtCache)
    , history_(history)
    , settings_(settings)
    , sources_(sources)
    , messages_(messages)
    , playlistTracks_(playlistTracks)
    , positionSave_(kPositionSaveIntervalMs, [this]() { savePosition(); })
{
    connect(&playback_, &Playback::PlaybackController::positionChanged, &positionSave_, &Timing::Throttle::trigger);
    connect(&playback_, &Playback::PlaybackController::playingChanged, this, [this](bool playing) {
        if (!playing)
            savePosition();
        if (context_.isRadio())
            emit canRefreshChanged();
    });
    connect(&playback_, &Playback::PlaybackController::playModeChanged, this, [this]() {
        if (context_.isRadio())
            emit canRefreshChanged();
    });
    connect(this, &ActivePlaylist::contextChanged, this, &ActivePlaylist::titleChanged);
    connect(this, &ActivePlaylist::contextChanged, this, &ActivePlaylist::isRadioChanged);
    connect(this, &ActivePlaylist::contextChanged, this, &ActivePlaylist::canRefreshChanged);
    connect(this, &ActivePlaylist::entriesChanged, this, &ActivePlaylist::countChanged);
    connect(&playback_, &Playback::PlaybackController::playOrderChanged, this, &ActivePlaylist::entriesChanged);
    connect(&playback_, &Playback::PlaybackController::queueChanged, this, [this]() {
        // Queue edits can change the saved order and shift the current row
        // without a track change. Keep the same filters as on restore.
        const bool hadInputs = !restoredInputs_.isEmpty();
        const bool radio = playback_.isRadio();
        restoredInputs_.clear();
        QVector<Playback::QueueEntry> playlistTracks;
        int position = 0;
        for (const auto& entry : playback_.queue()) {
            if (!persistsEntry(entry))
                continue;
            if (!entry.localInput.isEmpty()) {
                restoredInputs_.append({ position, entry });
            } else {
                if (!radio)
                    playlistTracks.append(entry);
                ++position;
            }
        }
        if (context_.isValid() && context_.isRadio() == radio) {
            mirrorsQueue_ = true;
            if (!radio)
                tracks_ = std::move(playlistTracks);
            saveQueuePosition();
        }
        if (mirrorsQueue_ || hadInputs || !restoredInputs_.isEmpty())
            saveCachedTracks();
        emit entriesChanged();
    });
    connect(&playback_, &Playback::PlaybackController::trackChanged, this,
        [this](const Track& track, const QString& sourceId) {
            const auto& entry = playback_.queue()[playback_.currentIndex()];
            savedQueueUid_ = entry.uid;
            if (!context_.isValid() || !persistsEntry(entry)
                || (entry.localInput.isEmpty() && !context_.isHistory && sourceId != context_.sourceId))
                return;
            persistedQueueUid_ = entry.uid;
            saveQueuePosition();
            const QString localId = entry.localInput.isEmpty() ? QString() : track.id;
            if (lastLocalInputId_ != localId) {
                lastLocalInputId_ = localId;
                saveCachedTracks();
            }
        });
    connect(&playlistEditing, &App::PlaylistEditing::playlistEdited, this, &ActivePlaylist::applyPlaylistEdit);
    // What resumePlayback() goes by next run: on whenever a track starts,
    // off only when the user pauses or stops — not when quitting stops it.
    connect(&playback_, &Playback::PlaybackController::playingChanged, this, [this](bool playing) {
        if (playing)
            settings_.setWasPlaying(true);
    });
    connect(&playback_, &Playback::PlaybackController::halted, this, [this]() {
        resumePending_ = false;
        settings_.setWasPlaying(false);
    });

    // Restore the last active playlist (without playing it). History is
    // local, so it's restored right away; a source's playlist has to wait
    // for that source to list its playlists.
    const Config::Settings::ActivePlaylistRef saved = settings_.lastActivePlaylist();
    loadCachedTracks();
    connect(&trackStates_, &Library::TrackStates::feedbackChanged, this,
        [this](const QString& sourceId, const QString& trackId) {
            ++feedbackRevision_;
            if (!context_.isValid())
                return;
            for (const Playback::QueueEntry& entry : entries()) {
                if (entry.sourceId == sourceId && entry.track.id == trackId) {
                    saveCachedTracks();
                    break;
                }
            }
        });
    connect(&sources_, &Sources::playlistsLoaded, this, [this](const QString& sourceId, const QList<Playlist>&) {
        // What played before its source was up gets going: downloads
        // behind it, and a radio's station.
        playback_.sourceCameUp(sourceId);
        // What failed to load for lack of a network, now that there is one.
        if (tracksStale_ && !context_.isHistory && playlistHasSource(context_.playlist)
            && context_.sourceId == sourceId && pendingRestore_.playlistId.isEmpty()
            && !sources_.listingFailed(sourceId))
            loadTracks(context_).detach();
        // Not for a restored queue that only waits: a station starts with the play.
        if (context_.isRadio() && context_.sourceId == sourceId && playback_.awaitsStation() && playbackActive())
            attachStation(sourceId, context_.playlist.id).detach();
        // Asked to play with nothing saved of the radio and its source away.
        if (context_.isRadio() && context_.sourceId == sourceId && pendingRestore_.playlistId.isEmpty())
            resumePlayback();
        if (context_.isRadio() && context_.sourceId == sourceId && !tracks_.isEmpty()) {
            const QString playlistId = context_.playlist.id;
            QTimer::singleShot(refreshDelayMs_, this,
                [this, sourceId, playlistId]() { refreshRadioLikes(sourceId, playlistId).detach(); });
        }
    });
    Playlist savedPlaylist {};
    savedPlaylist.kind = saved.kind;
    if (saved.kind == QStringLiteral("history")) {
        if (!context_.isValid())
            setContext(historyContext());
        loadTracks(context_).detach();
    } else if (playlistHasSource(savedPlaylist) && !saved.sourceId.isEmpty() && !saved.playlistId.isEmpty()) {
        pendingRestore_ = saved;
        connect(&sources_, &Sources::playlistsLoaded, this, &ActivePlaylist::restoreFrom);
    }

    resumePending_ = settings_.resumePlaybackAtStartup() && settings_.wasPlaying()
        && (context_.isValid() || !pendingRestore_.playlistId.isEmpty());
    if (resumePending_) {
        // The saved song plays from disk, if it is there. Later, so that
        // whoever listens to playback is connected by then.
        QMetaObject::invokeMethod(this, &ActivePlaylist::resumeFromCache, Qt::QueuedConnection);
    }
    // What's saved is the queue too, before anything plays: shown with its
    // rows editable. After the resume above, which may play it from the disk.
    QMetaObject::invokeMethod(this, &ActivePlaylist::restoreQueue, Qt::QueuedConnection);
    // History is back already, but a saved song that is not on disk can only
    // play once the source it came from is up.
    connect(&sources_, &Sources::playlistsLoaded, this, [this](const QString& sourceId, const QList<Playlist>&) {
        if (resumePending_ && (context_.isHistory || !playlistHasSource(context_.playlist))
            && !tracks_.isEmpty() && tracks_[resumeIndex()].sourceId == sourceId)
            resumePlayback();
    });
}

void ActivePlaylist::resumeAtStartup()
{
    if (playbackActive()) {
        // The service can outlive the car's system pause.
        playback_.resumeCurrent();
        return;
    }
    if (pendingRestore_.playlistId.isEmpty()) {
        resume();
        return;
    }
    resumePending_ = true;
    resumeFromCache();
}

void ActivePlaylist::resume()
{
    if (playback_.hasCurrentTrack() || playback_.isStarting())
        return;
    // Stopped, or the track couldn't be started: the queue is still there.
    if (playback_.hasQueue()) {
        resumePosition();
        playRow(qMax(0, savedRow()));
        return;
    }
    if (!context_.isValid() && pendingRestore_.playlistId.isEmpty())
        return;
    resumePending_ = true;
    resumeFromCache();
    if (!resumePending_ || !context_.isValid())
        return; // playing already, or restoreFrom() takes it from here
    // What was saved plays without waiting for the source to list anything:
    // the player itself waits for the source, and shows that it does.
    if (!tracks_.isEmpty()) {
        if (!context_.isRadio()) {
            resumePending_ = false;
            resumePosition();
            int index = resumeIndex();
            const auto queue = restoredQueue(index);
            playback_.loadQueue(queue, index);
        } else if (offline_ && offline_(context_.sourceId)) {
            resumePlayback();
        } else {
            resumePending_ = false;
            resumePosition();
            playSavedRadio();
            // Else it comes once the source is up (see the constructor).
            if (sourceAnswers(context_.sourceId))
                attachStation(context_.sourceId, context_.playlist.id).detach();
        }
        return;
    }
    if (!pendingRestore_.playlistId.isEmpty() || context_.isHistory || !playlistHasSource(context_.playlist))
        return;
    if (context_.isRadio()) {
        if (sourceAnswers(context_.sourceId) || !sourceManager_.isStarting(context_.sourceId))
            resumePlayback();
    } else if (sourceAnswers(context_.sourceId)) {
        loadTracks(context_).detach();
    }
}

void ActivePlaylist::step(int delta)
{
    if (playback_.hasCurrentTrack() || playback_.isStarting())
        return;
    const int saved = savedRow();
    const int row = saved + delta;
    if (saved < 0 || row < 0 || row >= count()) {
        resume();
        return;
    }
    playRow(row);
}

void ActivePlaylist::loadCachedTracks()
{
    QFile file(cachedTracksPath(settings_));
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject())
        return;
    const QJsonObject data = document.object();
    const Config::Settings::ActivePlaylistRef saved = settings_.lastActivePlaylist();
    if (data.value(QStringLiteral("sourceId")).toString() != saved.sourceId
        || data.value(QStringLiteral("playlistId")).toString() != saved.playlistId
        || data.value(QStringLiteral("kind")).toString() != saved.kind)
        return;
    try {
        const QJsonValue playlist = data.value(QStringLiteral("playlist"));
        const QJsonValue rows = data.value(QStringLiteral("tracks"));
        if (!playlist.isObject() || !rows.isArray())
            return;
        QJsonObject header = playlist.toObject();
        Playlist localKind {};
        localKind.kind = saved.kind;
        const bool local = !playlistHasSource(localKind);
        // The saved context carries the front-only kind. Validate the rest
        // of the header with the same parser used for source playlists.
        if (local && header.value(QStringLiteral("kind")).toString() == saved.kind)
            header.insert(QStringLiteral("kind"), QStringLiteral("playlist"));
        Playlist cachedPlaylist = Playlist::fromJson(header);
        if (local)
            cachedPlaylist.kind = saved.kind;
        if (cachedPlaylist.id != saved.playlistId)
            return;
        context_ = { saved.sourceId, cachedPlaylist, saved.kind == QStringLiteral("history") };
        coverArtCache_.assignSource(saved.sourceId, cachedPlaylist.coverUrl.value_or(QString()));
        for (const QJsonValue& row : rows.toArray()) {
            if (!row.isObject())
                continue;
            const QJsonObject entry = row.toObject();
            if (entry.value(QStringLiteral("track")).isObject()) {
                try {
                    const QString sourceId = entry.value(QStringLiteral("sourceId")).toString();
                    const Track track = Track::fromJson(entry.value(QStringLiteral("track")).toObject());
                    tracks_.append({ sourceId, track });
                    trackStates_.observe(sourceId, track, /*onlyIfUnknown=*/true);
                    coverArtCache_.assignSource(sourceId, { track });
                } catch (const Rpc::ProtocolParseError&) {
                    continue;
                }
            }
        }
        lastLocalInputId_ = data.value(QStringLiteral("lastLocalInput")).toString();
        for (const QJsonValue& value : data.value(QStringLiteral("localInputs")).toArray()) {
            const QJsonObject row = value.toObject();
            const QString uri = row.value(QStringLiteral("url")).toString();
            const QUrl url(uri);
            if (!Playback::AudioPlayer::isLocalInput(url))
                continue;
            try {
                const Track track = Track::fromJson(row.value(QStringLiteral("track")).toObject());
                restoredInputs_.append({ row.value(QStringLiteral("position")).toInt(),
                    { QStringLiteral("local-file"), track, true, uri, true } });
            } catch (const Rpc::ProtocolParseError&) {
                continue;
            }
        }
    } catch (const Rpc::ProtocolParseError&) {
        context_ = { };
        tracks_.clear();
        restoredInputs_.clear();
        lastLocalInputId_.clear();
    }
}

void ActivePlaylist::saveCachedTracks() const
{
    if (!context_.isValid())
        return;
    QJsonArray rows;
    const QVector<Playback::QueueEntry>& entries
        = context_.isRadio() && playback_.isRadio() ? playback_.queue() : tracks_;
    for (const Playback::QueueEntry& entry : entries) {
        if (!entry.localInput.isEmpty() || !persistsEntry(entry))
            continue;
        Track track = entry.track;
        const Library::TrackState state = trackStates_.state(entry.sourceId, track.id);
        if (state.liked)
            track.liked = state.liked;
        if (state.disliked)
            track.disliked = state.disliked;
        rows.append(QJsonObject {
            { QStringLiteral("sourceId"), entry.sourceId }, { QStringLiteral("track"), track.toJson() } });
    }
    QJsonArray inputs;
    for (const auto& [position, entry] : restoredInputs_)
        inputs.append(QJsonObject { { QStringLiteral("position"), position },
            { QStringLiteral("url"), entry.localInput }, { QStringLiteral("track"), entry.track.toJson() } });
    const QJsonObject data { { QStringLiteral("sourceId"), context_.sourceId },
        { QStringLiteral("playlistId"), context_.playlist.id },
        { QStringLiteral("kind"), context_.isHistory ? QStringLiteral("history") : context_.playlist.kind },
        { QStringLiteral("playlist"), context_.playlist.toJson() }, { QStringLiteral("tracks"), rows },
        { QStringLiteral("localInputs"), inputs }, { QStringLiteral("lastLocalInput"), lastLocalInputId_ } };
    const QString path = cachedTracksPath(settings_);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        file.write(QJsonDocument(data).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

PlaylistContext ActivePlaylist::historyContext() const
{
    PlaylistContext context;
    context.isHistory = true;
    context.playlist = Playlist { QStringLiteral("history"), tr("History"), std::nullopt, std::nullopt,
        static_cast<int>(history_.entries().size()), QStringLiteral("playlist") };
    return context;
}

QVector<Playback::QueueEntry> ActivePlaylist::entries() const
{
    if (!playback_.hasQueue())
        return storageEntries();
    if (!playback_.shuffleActive())
        return playback_.queue();
    QVector<Playback::QueueEntry> rows;
    rows.reserve(playback_.queue().size());
    for (const int index : playback_.playOrder())
        rows.append(playback_.queue()[index]);
    return rows;
}

int ActivePlaylist::currentRow() const
{
    return playback_.hasCurrentTrack() ? rowForQueueIndex(playback_.currentIndex()) : -1;
}

int ActivePlaylist::rowForQueueIndex(int index) const
{
    if (index < 0 || index >= playback_.queue().size())
        return -1;
    return playback_.shuffleActive() ? int(playback_.playOrder().indexOf(index)) : index;
}

int ActivePlaylist::queueIndexForRow(int row) const
{
    if (row < 0 || row >= playback_.queue().size())
        return -1;
    return playback_.shuffleActive() ? playback_.playOrder()[row] : row;
}

QVector<Playback::QueueEntry> ActivePlaylist::storageEntries() const
{
    if (mirrorsQueue_ || playback_.hasQueue())
        return playback_.queue();
    if (restoredInputs_.isEmpty())
        return tracks_;
    int unused = 0;
    return restoredQueue(unused);
}

int ActivePlaylist::resumeIndex() const
{
    const QString savedId = settings_.lastActiveTrackId();
    int savedIndex = settings_.lastActiveTrackIndex();
    if (savedId.isEmpty() || tracks_.isEmpty())
        return 0;
    if (!restoredInputs_.isEmpty()) {
        int unused = 0;
        const auto rows = restoredQueue(unused);
        if (savedIndex >= 0 && savedIndex < rows.size() && rows[savedIndex].track.id == savedId
            && rows[savedIndex].localInput.isEmpty()) {
            savedIndex -= int(std::count_if(rows.cbegin(), rows.cbegin() + savedIndex,
                [](const Playback::QueueEntry& entry) { return !entry.localInput.isEmpty(); }));
        }
    }
    if (savedIndex >= 0 && savedIndex < tracks_.size() && tracks_[savedIndex].track.id == savedId)
        return savedIndex;
    for (int i = 0; i < tracks_.size(); ++i) {
        if (tracks_[i].track.id == savedId)
            return i;
    }
    return 0;
}

int ActivePlaylist::savedRow() const
{
    return playback_.hasQueue() ? rowForQueueIndex(liveSavedIndex()) : savedIndex(storageEntries());
}

int ActivePlaylist::savedIndex(const QVector<Playback::QueueEntry>& rows) const
{
    const QString savedId = settings_.lastActiveTrackId();
    if (savedId.isEmpty())
        return -1;
    const int savedIndex = settings_.lastActiveTrackIndex();
    if (savedIndex >= 0 && savedIndex < rows.size() && rows[savedIndex].track.id == savedId)
        return savedIndex;
    for (int i = 0; i < rows.size(); ++i) {
        if (rows[i].track.id == savedId)
            return i;
    }
    return -1;
}

int ActivePlaylist::liveSavedIndex() const
{
    const auto& queue = playback_.queue();
    for (int index = 0; index < queue.size(); ++index) {
        if (queue[index].uid == savedQueueUid_)
            return index;
    }
    return savedIndex(queue);
}

bool ActivePlaylist::persistsEntry(const Playback::QueueEntry& entry) const
{
    if (!entry.localInput.isEmpty())
        return entry.persistentInput;
    return !entry.userQueued && (!context_.isRadio() || entry.sourceId == context_.sourceId);
}

void ActivePlaylist::saveQueuePosition()
{
    if (persistedQueueUid_ == 0)
        return;
    // Temporary inserts can shift the song in queue(), but they aren't in
    // the snapshot that the saved index will be read against next run.
    int index = 0;
    for (const auto& entry : playback_.queue()) {
        if (!persistsEntry(entry))
            continue;
        if (entry.uid == persistedQueueUid_) {
            settings_.setLastActiveTrack(entry.track.id, index);
            return;
        }
        ++index;
    }
}

std::optional<Playback::QueueEntry> ActivePlaylist::savedEntry() const
{
    const auto rows = storageEntries();
    const int index = playback_.hasQueue() ? liveSavedIndex() : savedIndex(rows);
    if (index < 0)
        return std::nullopt;
    return rows[index];
}

void ActivePlaylist::setContext(const PlaylistContext& context)
{
    const bool changed = !context_.sameAs(context);
    context_ = context;
    coverArtCache_.assignSource(context_.sourceId, context_.playlist.coverUrl.value_or(QString()));
    if (changed) {
        tracksStale_ = false;
        tracks_.clear();
        mirrorsQueue_ = false;
        restoredInputs_.clear();
        lastLocalInputId_.clear();
        savedQueueUid_ = 0;
        persistedQueueUid_ = 0;
    }
    if (playlistHasSource(context.playlist))
        sources_.model().setActivePlaylist(context.isHistory ? QString() : context.sourceId,
            context.isHistory ? QStringLiteral("history") : context.playlist.id);
    else
        sources_.model().setActivePlaylist({}, {});
    settings_.setLastActivePlaylist({ context.isHistory ? QString() : context.sourceId, context.playlist.id,
        context.isHistory ? QStringLiteral("history") : context.playlist.kind });
    // Something the user made active wins over what's still to restore.
    pendingRestore_ = Config::Settings::ActivePlaylistRef();
    if (changed)
        resumePending_ = false;
    emit contextChanged();
    emit entriesChanged();
}

void ActivePlaylist::refreshHeader(const PlaylistContext& context)
{
    if (!context_.sameAs(context) || context_.playlist.kind != context.playlist.kind)
        return;
    context_.playlist = context.playlist;
    saveCachedTracks();
    emit contextChanged();
}

void ActivePlaylist::activate(
    const PlaylistContext& context, const QVector<Playback::QueueEntry>& entries, int startIndex)
{
    if (context.isRadio()) {
        startRadio(context.sourceId, context.playlist.id, context).detach();
        emit activated();
        return;
    }
    QVector<Playback::QueueEntry> queue = entries;
    if (queue.isEmpty() && context.isHistory) {
        for (const History::HistoryEntry& e : history_.entries())
            queue.append(Playback::QueueEntry { e.sourceId, e.track });
    }
    if (queue.isEmpty())
        return;
    setContext(context);
    tracks_ = queue;
    saveCachedTracks();
    playback_.loadQueue(queue, qBound(0, startIndex, int(queue.size()) - 1));
    emit activated();
}

Rpc::Task<void> ActivePlaylist::activateAndPlay(QString sourceId, Playlist playlist)
{
    PlaylistContext context { sourceId, playlist };
    if (!playlistHasSource(playlist)) {
        if (context_.sameAs(context))
            play();
        co_return;
    }
    if (context.isRadio()) {
        activate(context, { }, 0);
        co_return;
    }
    // Its tracks as they were last listed play at once when the source
    // can't answer (still starting, or no network): the downloaded ones
    // sound, and the source catches up behind them (see tracksStale_).
    const Rpc::RpcClient* client = sourceManager_.client(sourceId);
    if (client == nullptr || !client->available()) {
        if (activateFromCache(context))
            co_return;
    }
    try {
        App::FetchedTracks fetched = co_await App::fetchTracks(
            sourceManager_, trackStates_, coverArtCache_, sourceId, playlist, &playlistTracks_);
        if (fetched.playlist)
            context.playlist = *fetched.playlist;
        activate(context, fetched.entries, 0);
    } catch (const std::exception& e) {
        qCWarning(lcActivePlaylist) << "loading tracks failed for" << sourceId << ":" << e.what();
        if (activateFromCache(context))
            co_return;
        messages_.failure(QString(), e, /*quietOffline=*/true);
    }
}

bool ActivePlaylist::activateFromCache(const PlaylistContext& context)
{
    const std::optional<QVector<Playback::QueueEntry>> cached
        = App::cachedTracks(playlistTracks_, trackStates_, coverArtCache_, context.sourceId, context.playlist);
    if (!cached)
        return false;
    qCInfo(lcActivePlaylist) << "playing" << context.playlist.id << "from its saved tracks";
    activate(context, *cached, 0);
    tracksStale_ = true; // refreshed once its source lists its playlists
    return true;
}

StartRadioParams ActivePlaylist::radioParams(const QString& sourceId, const QString& seed) const
{
    StartRadioParams params { seed };
    // A station knows what it has served since it was started, no more:
    // what played before that is in History.
    const int days = settings_.sourceRadioRepeatDays(sourceId);
    const QList<Track> recent = history_.recentTracks(sourceId, settings_.sourceRadioRepeatGap(sourceId),
        days > 0 ? QDateTime::currentDateTimeUtc().addDays(-days) : QDateTime());
    if (recent.isEmpty())
        return params;
    // The ids for a source before 1.18; the titles and artists let a newer
    // one hold back other versions of these songs too.
    QStringList ids;
    QList<RecentTrack> tracks;
    for (const Track& track : recent) {
        ids.append(track.id);
        QStringList artists;
        for (const Artist& artist : track.artists)
            artists.append(artist.name);
        tracks.append(RecentTrack { track.id, track.title, artists });
    }
    params.recentTrackIds = ids;
    params.recentTracks = tracks;
    return params;
}

Rpc::Task<void> ActivePlaylist::startRadio(
    QString sourceId, QString seed, PlaylistContext context, std::optional<Track> leadTrack)
{
    Rpc::RpcClient* client = sourceManager_.client(sourceId);
    if (client == nullptr)
        co_return;
    // Known to be offline: nothing to ask — and the asking can take longer
    // than the call may (a name lookup with no network), to fail as a
    // timeout rather than as "offline".
    if (offline_ && offline_(sourceId)) {
        startOfflineRadio(context, client->sourceName(), leadTrack);
        co_return;
    }
    startingRadio_ = true;
    emit startingRadioChanged(true);
    try {
        StartRadioResult result = co_await Rpc::catalogStartRadio(*client, radioParams(sourceId, seed));
        QList<Track> initialTracks = result.initialTracks;
        if (leadTrack) {
            // The station may serve it too, or not at all. (An old station
            // session cannot be resumed either, but its last song can lead
            // the new one.)
            initialTracks.removeIf([&](const Track& track) { return track.id == leadTrack->id; });
        }
        trackStates_.observe(sourceId, initialTracks);
        if (leadTrack)
            trackStates_.observe(sourceId, *leadTrack, /*onlyIfUnknown=*/true);
        if (leadTrack)
            initialTracks.prepend(*leadTrack);
        coverArtCache_.assignSource(sourceId, initialTracks);
        beginRadio(context, result.stationId, initialTracks, leadTrack.has_value());
    } catch (const Rpc::RpcCallException& e) {
        qCWarning(lcActivePlaylist) << "starting radio failed for" << sourceId << ":" << e.what();
        // No network — or no answer, and the service found offline meanwhile:
        // what's on the disk plays; the station comes later.
        if (e.isOffline() || (offline_ && offline_(sourceId)))
            startOfflineRadio(context, client->sourceName(), leadTrack);
        else
            messages_.failure(QString(), e);
    } catch (const std::exception& e) {
        qCWarning(lcActivePlaylist) << "starting radio failed for" << sourceId << ":" << e.what();
        messages_.failure(QString(), e);
    }
    startingRadio_ = false;
    emit startingRadioChanged(false);
}

void ActivePlaylist::beginRadio(
    const PlaylistContext& context, const QString& stationId, const QList<Track>& tracks, bool led)
{
    // First, so the queue playback emits lands in the main list under the
    // right playlist.
    setContext(context);
    if (!led || !playback_.continueAsRadio(context.sourceId, stationId, tracks)) {
        playback_.startRadio(context.sourceId, stationId, tracks);
        return;
    }
    // The same track plays on, so no trackChanged says where the new
    // queue is at.
    savedQueueUid_ = persistedQueueUid_ = playback_.queue()[playback_.currentIndex()].uid;
    saveQueuePosition();
}

bool ActivePlaylist::playbackActive() const { return playback_.hasCurrentTrack() || playback_.isStarting(); }

void ActivePlaylist::restoreQueue()
{
    if (playback_.hasQueue() || !context_.isValid() || tracks_.isEmpty() || startingRadio_)
        return;
    int unused = 0;
    playback_.restoreQueue(restoredQueue(unused), context_.isRadio() ? context_.sourceId : QString());
}

QVector<Playback::QueueEntry> ActivePlaylist::restoredQueue(int& baseIndex) const
{
    QVector<Playback::QueueEntry> entries = tracks_;
    int added = 0;
    for (const auto& [position, entry] : restoredInputs_) {
        const int target = qBound(0, position + added, int(entries.size()));
        entries.insert(target, entry);
        if (target <= baseIndex)
            ++baseIndex;
        ++added;
    }
    return entries;
}

void ActivePlaylist::reportLocalInputError()
{
    messages_.error(tr("Couldn't open the audio file. Check its permissions."));
}

void ActivePlaylist::playNow(const QString& sourceId, const Track& track)
{
    insert({ sourceId, track, true }, Insertion::PlayNow);
}

void ActivePlaylist::playNext(const QString& sourceId, const Track& track)
{
    insert({ sourceId, track, true }, Insertion::Next);
}

void ActivePlaylist::addToQueue(const QString& sourceId, const Track& track)
{
    insert({ sourceId, track, true }, Insertion::End);
}

void ActivePlaylist::playLocalInput(const Track& track, const QString& url, bool persistent)
{
    Playback::QueueEntry input { QStringLiteral("local-file"), track, true, url, persistent };
    if (!context_.isValid() && persistent) {
        const Playlist opened { QStringLiteral("opened-audio"), tr("Opened audio"), std::nullopt, std::nullopt, 1,
            QStringLiteral("playlist") };
        setContext({ input.sourceId, opened });
    }
    insert(std::move(input), Insertion::PlayNow);
}

void ActivePlaylist::insert(Playback::QueueEntry entry, Insertion where)
{
    if (where == Insertion::PlayNow)
        resumePending_ = false;
    const int head = playback_.playOrderHead();
    const bool atEnd = where == Insertion::End;
    if (playback_.hasQueue()) {
        const auto& queue = playback_.queue();
        if (where == Insertion::PlayNow && head >= 0 && entry.localInput.isEmpty()) {
            const auto matches = [&entry](const Playback::QueueEntry& existing) {
                return existing.sourceId == entry.sourceId && existing.track.id == entry.track.id;
            };
            if (matches(queue[head])) {
                playback_.resumeCurrent();
                return;
            }
            if (playback_.hasCurrentTrack() && matches(queue[playback_.currentIndex()])) {
                playback_.playAt(playback_.currentIndex());
                return;
            }
        }
        const int after = head >= 0 ? head : liveSavedIndex();
        playback_.insertQueueEntry(std::move(entry), atEnd ? -1 : after, where == Insertion::PlayNow || head < 0);
        return;
    }

    // A cached playlist can be visible before the playback queue exists.
    // Start with its stored order so shuffle still has the original playlist.
    auto entries = storageEntries();
    const int saved = savedIndex(entries);
    const int position = atEnd || saved < 0 ? int(entries.size()) : saved + 1;
    entries.insert(position, std::move(entry));
    if (context_.isRadio()) {
        playback_.loadRadioQueue(context_.sourceId, QString(), std::move(entries), position);
        if (sourceAnswers(context_.sourceId))
            attachStation(context_.sourceId, context_.playlist.id).detach();
    } else {
        playback_.loadQueue(entries, position);
    }
}

void ActivePlaylist::play()
{
    if (!context_.isValid())
        return;
    if (context_.isRadio()) {
        // Nothing is playing and what's queued is only what was restored.
        const bool restored = !playback_.hasQueue() || (playback_.awaitsStation() && !playbackActive());
        const std::optional<Track> resumeTrack = restored && !tracks_.isEmpty()
            ? std::optional<Track>(tracks_[resumeIndex()].track)
            : std::nullopt;
        if (resumeTrack)
            resumePosition();
        // The source can't start a station yet: what's saved of it plays —
        // or, with nothing saved and the source not merely starting, what's
        // on the disk.
        if (resumeTrack && !sourceAnswers(context_.sourceId))
            playSavedRadio(resumeIndex());
        else if (!resumeTrack && !sourceAnswers(context_.sourceId) && !sourceManager_.isStarting(context_.sourceId))
            startOfflineRadio(context_, sources_.model().sourceName(context_.sourceId));
        else
            startRadio(context_.sourceId, context_.playlist.id, context_, resumeTrack).detach();
    } else if (playback_.hasQueue()) {
        const bool stopped = !playback_.hasCurrentTrack() && savedRow() >= 0;
        if (stopped)
            resumePosition();
        playRow(stopped ? savedRow() : 0);
    } else if (!restoredInputs_.isEmpty()) {
        resumePosition();
        int index = resumeIndex();
        auto queue = restoredQueue(index);
        playback_.loadQueue(queue, qMin(index, int(queue.size()) - 1));
        emit activated();
    } else {
        resumePosition();
        activate(context_, tracks_, resumeIndex());
    }
}

void ActivePlaylist::restartRadio()
{
    if (!context_.isRadio() || startingRadio_)
        return;
    if (!sourceAnswers(context_.sourceId) && !sourceManager_.isStarting(context_.sourceId))
        startOfflineRadio(context_, sources_.model().sourceName(context_.sourceId));
    else
        startRadio(context_.sourceId, context_.playlist.id, context_).detach();
}

bool ActivePlaylist::canRefresh() const
{
    if (context_.isRadio())
        return playback_.isRadio() && playback_.isPlaying();
    return context_.canRefresh();
}

void ActivePlaylist::refresh()
{
    if (!canRefresh())
        return;
    if (context_.isRadio()) {
        restartRadio();
        return;
    }
    if (loading_)
        return;
    loadTracks(context_, /*explicitRefresh=*/true).detach();
}

void ActivePlaylist::playRow(int row)
{
    if (playback_.hasQueue()) {
        const int index = queueIndexForRow(row);
        if (index >= 0) {
            if (row != savedRow())
                resumePending_ = false;
            playback_.playAt(index);
        }
        // A restored radio: the station attaches behind what plays.
        if (context_.isRadio() && playback_.awaitsStation() && sourceAnswers(context_.sourceId))
            attachStation(context_.sourceId, context_.playlist.id).detach();
    } else if (!restoredInputs_.isEmpty()) {
        auto queue = entries();
        if (row < 0 || row >= queue.size())
            return;
        if (context_.isRadio()) {
            playback_.loadRadioQueue(context_.sourceId, QString(), std::move(queue), row);
            if (sourceAnswers(context_.sourceId))
                attachStation(context_.sourceId, context_.playlist.id).detach();
        } else {
            playback_.loadQueue(queue, row);
        }
    } else if (context_.isRadio() && row >= 0 && row < tracks_.size() && !sourceAnswers(context_.sourceId))
        playSavedRadio(row); // the station attaches once its source is up (attachStation())
    else if (context_.isRadio() && row >= 0 && row < tracks_.size())
        startRadio(context_.sourceId, context_.playlist.id, context_, tracks_[row].track).detach();
    else
        activate(context_, tracks_, row);
}

bool ActivePlaylist::removeFromQueue(quint64 uid) { return playback_.removeFromQueue(uid); }

bool ActivePlaylist::moveInQueue(quint64 uid, quint64 beforeUid) { return playback_.moveInQueue(uid, beforeUid); }

bool ActivePlaylist::moveToPlayNext(quint64 uid)
{
    return playback_.moveToPlayNext(uid, liveSavedIndex());
}

bool ActivePlaylist::canMoveToPlayNext(quint64 uid) const
{
    const auto& queue = playback_.queue();
    const auto order = playback_.playOrder();
    const int head = playback_.playOrderHead();
    const int mark = head >= 0 ? head : liveSavedIndex();
    for (int index = 0; index < queue.size(); ++index) {
        if (queue[index].uid == uid) {
            return index != mark && playback_.canEditQueueIndex(index)
                && order.indexOf(index) != order.indexOf(mark) + 1;
        }
    }
    return false;
}

Rpc::Task<void> ActivePlaylist::loadTracks(PlaylistContext context, bool explicitRefresh)
{
    if (context.isRadio() || (!context.isHistory && !playlistHasSource(context.playlist)))
        co_return;
    QVector<Playback::QueueEntry> entries;
    bool loaded = true;
    std::optional<Playlist> playlist;
    if (context.isHistory) {
        for (const History::HistoryEntry& e : history_.entries())
            entries.append(Playback::QueueEntry { e.sourceId, e.track });
    } else {
        loading_ = true;
        emit loadingChanged(true);
        try {
            App::FetchedTracks fetched = co_await App::fetchTracks(
                sourceManager_, trackStates_, coverArtCache_, context.sourceId, context.playlist, &playlistTracks_);
            entries = std::move(fetched.entries);
            playlist = std::move(fetched.playlist);
        } catch (const std::exception& e) {
            qCWarning(lcActivePlaylist) << "loading tracks failed for" << context.sourceId << ":" << e.what();
            if (explicitRefresh)
                messages_.failure(QString(), e, /*quietOffline=*/true);
            loaded = false;
        }
        loading_ = false;
        emit loadingChanged(false);
    }
    // Only if it's still the active playlist.
    if (!context_.sameAs(context))
        co_return;
    tracksStale_ = !loaded;
    if (loaded) {
        if (playlist)
            context_.playlist = *playlist;
        if (playlist)
            emit contextChanged();
        // A queue that only waits (restoreQueue()) takes the fresh tracks too.
        if (mirrorsQueue_ && !playback_.isRadio() && (explicitRefresh || !playbackActive())) {
            playback_.replaceQueue(entries);
        } else {
            if (!mirrorsQueue_)
                tracks_ = std::move(entries);
            saveCachedTracks();
            emit entriesChanged();
        }
    }
    // History resumes once its song's source is up (see the constructor).
    if (!explicitRefresh && !context.isHistory)
        resumePlayback(); // the cached tracks, if the fresh ones failed
}

Rpc::Task<void> ActivePlaylist::refreshRadioLikes(QString sourceId, QString playlistId)
{
    Rpc::RpcClient* client = sourceManager_.client(sourceId);
    if (client == nullptr
        || !client->capabilities()
            .value(QStringLiteral("browse"))
            .toObject()
            .value(QStringLiteral("likedTracks"))
            .toBool())
        co_return;
    const quint64 generation = ++likesRefreshGeneration_;
    const quint64 feedbackRevision = feedbackRevision_;
    QSet<QString> likedIds;
    QSet<QString> seenCursors;
    std::optional<QString> cursor;
    try {
        while (true) {
            const ListLikedResult result = co_await Rpc::catalogListLiked(*client, ListLikedParams { cursor });
            for (const Track& track : result.tracks)
                likedIds.insert(track.id);
            if (!result.nextCursor || result.nextCursor->isEmpty() || seenCursors.contains(*result.nextCursor))
                break;
            seenCursors.insert(*result.nextCursor);
            cursor = result.nextCursor;
        }
    } catch (const std::exception& e) {
        qCWarning(lcActivePlaylist) << "loading liked tracks failed for" << sourceId << ":" << e.what();
        co_return;
    }
    if (generation != likesRefreshGeneration_ || feedbackRevision != feedbackRevision_ || !context_.isRadio()
        || context_.sourceId != sourceId || context_.playlist.id != playlistId)
        co_return;
    QList<Track> refreshed;
    for (const Playback::QueueEntry& entry : tracks_) {
        if (entry.sourceId != sourceId)
            continue;
        Track track = entry.track;
        track.liked = likedIds.contains(track.id);
        if (track.liked.value())
            track.disliked = false;
        refreshed.append(track);
    }
    trackStates_.observe(sourceId, refreshed);
    saveCachedTracks();
}

void ActivePlaylist::restoreFrom(const QString& sourceId, const QList<Playlist>& playlists)
{
    if (pendingRestore_.sourceId != sourceId)
        return;
    const QString playlistId = pendingRestore_.playlistId;
    // Unless something else became active in the meantime.
    if (context_.isValid() && (context_.sourceId != sourceId || context_.playlist.id != playlistId))
        return;
    const auto found = std::find_if(playlists.cbegin(), playlists.cend(),
        [&](const Playlist& playlist) { return playlist.id == playlistId; });
    // A listed playlist can come back in a later catalog (for example,
    // storage mounted after the app started). Keep the resume request too.
    if (found == playlists.cend() && (!context_.isValid()
            || (playlistIsListed(context_.playlist) && !context_.isRadio())))
        return;
    pendingRestore_ = Config::Settings::ActivePlaylistRef();
    disconnect(&sources_, &Sources::playlistsLoaded, this, &ActivePlaylist::restoreFrom);
    const bool resume = resumePending_;
    if (found != playlists.cend())
        setContext(PlaylistContext { sourceId, *found });
    // The restore itself isn't something else made active.
    resumePending_ = resume;
    if (context_.isRadio()) {
        resumePlayback();
    } else if (refreshDelayMs_ > 0 && !tracks_.isEmpty()) {
        // What's saved will do for now, and plays right away if it has to.
        resumePlayback();
        const PlaylistContext restored = context_;
        QTimer::singleShot(refreshDelayMs_, this, [this, restored]() {
            if (context_.sameAs(restored))
                loadTracks(context_).detach();
        });
    } else {
        loadTracks(context_).detach();
    }
}

void ActivePlaylist::savePosition()
{
    // Only of the track that's saved as the one left off at (not one someone
    // queued into a radio).
    if (playback_.hasCurrentTrack() && playback_.queue()[playback_.currentIndex()].uid == persistedQueueUid_)
        settings_.setLastActivePositionMs(playback_.positionMs());
}

void ActivePlaylist::resumePosition()
{
    playback_.resumeAt(settings_.lastActiveTrackId(), settings_.lastActivePositionMs());
}

void ActivePlaylist::resumePlayback()
{
    if (!resumePending_)
        return;
    resumePending_ = false;
    // The user got something playing first.
    if (playbackActive())
        return;
    if (!context_.isRadio() && tracks_.isEmpty())
        return;
    resumePosition();
    if (playlistHasSource(context_.playlist))
        qCInfo(lcActivePlaylist) << "resuming playback of" << context_.playlist.id;
    play();
}

void ActivePlaylist::resumeFromCache()
{
    if (!resumePending_ || !context_.isValid() || playbackActive())
        return;
    if (!lastLocalInputId_.isEmpty() && !restoredInputs_.isEmpty()) {
        int index = resumeIndex();
        auto queue = restoredQueue(index);
        const auto found = std::find_if(queue.cbegin(), queue.cend(),
            [this](const auto& entry) { return !entry.localInput.isEmpty() && entry.track.id == lastLocalInputId_; });
        if (found != queue.cend()) {
            const int start = int(found - queue.cbegin());
            resumePending_ = false;
            resumePosition();
            if (context_.isRadio())
                playback_.loadRadioQueue(context_.sourceId, QString(), std::move(queue), start);
            else
                playback_.loadQueue(queue, start);
            return;
        }
    }
    if (tracks_.isEmpty())
        return;
    const int index = resumeIndex();
    const Playback::QueueEntry& entry = tracks_[index];
    if (!playback_.preloader().isCached(entry.sourceId, entry.track.id))
        return;
    resumePending_ = false;
    if (playlistHasSource(context_.playlist))
        qCInfo(lcActivePlaylist) << "resuming playback of" << context_.playlist.id << "from the cache";
    resumePosition();
    // Not play()/activate(): the restore of the playlist (pendingRestore_)
    // is still to come, and freshens its tracks behind the playing queue.
    if (context_.isRadio())
        playSavedRadio();
    else {
        int start = index;
        const auto queue = restoredQueue(start);
        playback_.loadQueue(queue, start);
    }
}

bool ActivePlaylist::sourceAnswers(const QString& sourceId) const
{
    const Rpc::RpcClient* client = sourceManager_.client(sourceId);
    return client != nullptr && client->available();
}

void ActivePlaylist::startOfflineRadio(
    const PlaylistContext& context, const QString& sourceName, const std::optional<Track>& leadTrack)
{
    if (playOfflineRadio(context, leadTrack))
        return;
    // Asked for, and nothing happens: that is to be said, offline indicator
    // or not.
    messages_.error(tr("No network connection, and nothing of %1 is downloaded to play").arg(sourceName));
}

bool ActivePlaylist::playOfflineRadio(const PlaylistContext& context, const std::optional<Track>& leadTrack)
{
    // Its own saved tracks, if any of them can play.
    if (context_.sameAs(context)) {
        for (const Playback::QueueEntry& entry : tracks_) {
            if (playback_.preloader().isCached(entry.sourceId, entry.track.id)) {
                playSavedRadio();
                return true;
            }
        }
    }
    QList<Track> tracks = cachedRadioTracks(context.sourceId, Playback::PlaybackController::kOfflineRadioBatch);
    if (tracks.isEmpty())
        return false;
    qCInfo(lcActivePlaylist) << "no station for" << context.playlist.id << ": playing downloaded tracks";
    // Only if it can play: it does already, or it's on the disk.
    const bool led = leadTrack
        && ((playback_.hasCurrentTrack() && playback_.currentSourceId() == context.sourceId
                && playback_.currentTrack().id == leadTrack->id)
            || playback_.preloader().isCached(context.sourceId, leadTrack->id));
    if (led) {
        tracks.removeIf([&](const Track& track) { return track.id == leadTrack->id; });
        tracks.prepend(*leadTrack);
    }
    // No station: it's attached once the source is up (attachStation()).
    beginRadio(context, QString(), tracks, led);
    messages_.offline(tr("No network connection: playing downloaded tracks"));
    return true;
}

Rpc::Task<void> ActivePlaylist::playArtist(QString sourceId, QString artistId)
{
    Rpc::RpcClient* client = sourceManager_.client(sourceId);
    if (client == nullptr)
        co_return;
    const QString sourceName = client->sourceName();
    ArtistDetails artist;
    try {
        artist = co_await Rpc::catalogGetArtist(*client, GetArtistParams { artistId });
    } catch (const std::exception& e) {
        qCWarning(lcActivePlaylist) << "loading the artist failed for" << sourceId << ":" << e.what();
        messages_.failure(sourceName, e);
        co_return;
    }
    if (artist.popular)
        co_await activateAndPlay(sourceId, *artist.popular);
}

QList<Track> ActivePlaylist::cachedRadioTracks(const QString& sourceId, int count) const
{
    // Not again what's queued to come, nor what's playing.
    QSet<QString> queued;
    const QVector<Playback::QueueEntry>& queue = playback_.queue();
    for (int i = qMax(0, playback_.currentIndex()); i < queue.size(); ++i)
        queued.insert(queue[i].track.id);
    const auto usable = [&](const Track& track) {
        if (queued.contains(track.id) || !playback_.preloader().isCached(sourceId, track.id))
            return false;
        const Library::TrackState state = trackStates_.state(sourceId, track.id);
        return !state.disliked.value_or(false) && !state.unavailable;
    };
    // History newest first, then the radio's own tracks and the queue: the
    // order of when each played, the latest first.
    QList<Track> candidates;
    QSet<QString> seen;
    const auto consider = [&](const Track& track) {
        if (!seen.contains(track.id) && usable(track))
            candidates.append(track);
        seen.insert(track.id);
    };
    for (const History::HistoryEntry& entry : history_.entries()) {
        if (entry.sourceId == sourceId)
            consider(entry.track);
    }
    for (const Playback::QueueEntry& entry : tracks_) {
        if (entry.sourceId == sourceId)
            consider(entry.track);
    }
    for (const Playback::QueueEntry& entry : queue) {
        if (entry.sourceId == sourceId)
            consider(entry.track);
    }
    // The ones played lately wait, as a station holds them back.
    const QList<Track> recent = history_.recentTracks(sourceId, settings_.sourceRadioRepeatGap(sourceId));
    QSet<QString> recentIds;
    for (const Track& track : recent)
        recentIds.insert(track.id);
    QList<Track> fresh;
    QList<Track> lately;
    for (const Track& track : candidates)
        (recentIds.contains(track.id) ? lately : fresh).append(track);
    std::shuffle(fresh.begin(), fresh.end(), *QRandomGenerator::global());
    QList<Track> picked = fresh.mid(0, count);
    // Few enough downloaded to run out: the least lately played come again.
    for (int i = int(lately.size()) - 1; i >= 0 && picked.size() < count; --i)
        picked.append(lately[i]);
    return picked;
}

void ActivePlaylist::playSavedRadio(int index)
{
    int start = index >= 0 ? index : resumeIndex();
    auto queue = restoredQueue(start);
    playback_.loadRadioQueue(context_.sourceId, QString(), std::move(queue), start);
}

Rpc::Task<void> ActivePlaylist::attachStation(QString sourceId, QString seed)
{
    Rpc::RpcClient* client = sourceManager_.client(sourceId);
    if (client == nullptr)
        co_return;
    try {
        StartRadioResult result = co_await Rpc::catalogStartRadio(*client, radioParams(sourceId, seed));
        // Unless something else has been started meanwhile.
        if (!context_.isRadio() || context_.sourceId != sourceId || context_.playlist.id != seed
            || !playback_.awaitsStation())
            co_return;
        trackStates_.observe(sourceId, result.initialTracks);
        coverArtCache_.assignSource(sourceId, result.initialTracks);
        playback_.attachStation(sourceId, result.stationId, result.initialTracks);
    } catch (const std::exception& e) {
        // Tried again when the source lists its playlists next.
        qCWarning(lcActivePlaylist) << "starting the resumed radio failed for" << sourceId << ":" << e.what();
    }
}

void ActivePlaylist::dropTracks(const QString& sourceId, const QStringList& trackIds)
{
    if (context_.isHistory || context_.sourceId != sourceId || playbackActive())
        return;
    if (playback_.hasQueue()) {
        // Restored, not playing: the tracks go from the queue.
        QList<quint64> uids;
        for (const Playback::QueueEntry& entry : playback_.queue()) {
            if (entry.sourceId == sourceId && trackIds.contains(entry.track.id))
                uids.append(entry.uid);
        }
        for (const quint64 uid : uids)
            playback_.removeFromQueue(uid);
        if (!context_.isRadio())
            return; // the queue's change brought them down
    }
    const qsizetype removed
        = tracks_.removeIf([&](const Playback::QueueEntry& entry) { return trackIds.contains(entry.track.id); });
    if (removed == 0)
        return;
    saveCachedTracks();
    emit entriesChanged();
}

void ActivePlaylist::applyPlaylistEdit(
    const QString& sourceId, const Track& track, const QString& playlistId, bool added, int trackCount)
{
    if (context_.isHistory || !playlistHasSource(context_.playlist) || context_.sourceId != sourceId
        || context_.playlist.id != playlistId)
        return;
    context_.playlist.trackCount = trackCount;
    // A running queue stays as it is.
    if (playbackActive())
        return;
    if (playback_.hasQueue()) {
        // Restored, not playing: the queue takes the edit.
        if (added) {
            playback_.insertQueueEntry(Playback::QueueEntry { sourceId, track }, -1, false);
        } else {
            for (const Playback::QueueEntry& entry : playback_.queue()) {
                if (entry.track.id == track.id && !entry.userQueued) {
                    playback_.removeFromQueue(entry.uid);
                    break;
                }
            }
        }
        return;
    }
    if (added) {
        tracks_.append(Playback::QueueEntry { sourceId, track });
    } else {
        for (int i = 0; i < tracks_.size(); ++i) {
            if (tracks_[i].track.id == track.id) {
                tracks_.removeAt(i);
                break;
            }
        }
    }
    saveCachedTracks();
    emit entriesChanged();
}

} // namespace ViewModel
