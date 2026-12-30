#include "PlaybackController.h"

#include <QLoggingCategory>
#include <QRandomGenerator>
#include <QSet>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <numeric>
#include <stdexcept>

#include "AudioPlayer.h"
#include "Preloader.h"
#include "RpcMethods.h"
#include "StreamDownload.h"
#include "TrackCache.h"

namespace Playback {

namespace {
constexpr qint64 kResumeMinLeftMs = 5000;
}

namespace {
// A stream URL can be refused although it was just resolved (YouTube's
// googlevideo answers some with 403 Forbidden); a fresh one usually plays.
constexpr int kMaxStartRetries = 2;
Q_LOGGING_CATEGORY(lcPlayback, "cloudmus.playback")

QString trackKey(const QString& sourceId, const QString& trackId) { return sourceId + QChar(0x1f) + trackId; }

bool isUserQueued(const QueueEntry& entry) { return entry.userQueued || !entry.localInput.isEmpty(); }
}

PlaybackController::PlaybackController(Rpc::SourceManager& sourceManager, QObject* parent, const QString& trackCacheDir)
    : QObject(parent)
    , sourceManager_(sourceManager)
    , audioPlayer_(new AudioPlayer(this))
{
    QString cacheDir = trackCacheDir;
    if (cacheDir.isEmpty()) {
        ownCacheDir_ = std::make_unique<QTemporaryDir>();
        cacheDir = ownCacheDir_->path();
    }
    trackCache_ = new TrackCache(cacheDir, this);
    preloader_ = new Preloader(*trackCache_, this);
    preloader_->setResolver(
        [this](const QString& sourceId, const QString& trackId) -> std::optional<Preloader::Resolution> {
            Rpc::RpcClient* client = sourceManager_.client(sourceId);
            if (client == nullptr || !client->available())
                return std::nullopt;
            const QJsonObject playbackCaps = client->capabilities().value(QStringLiteral("playback")).toObject();
            if (!playbackCaps.value(QStringLiteral("resolveStream")).toBool())
                return std::nullopt;
            const int id = client->allocateRequestId();
            const QPointer<Rpc::RpcClient> guard(client);
            return Preloader::Resolution { resolveStreamAsync(guard, id, trackId), [guard, id]() {
                                              if (guard && guard->available())
                                                  Rpc::playbackCancel(*guard, CancelParams { id }).detach();
                                          } };
        });
    connect(preloader_, &Preloader::streamResolved, this, &PlaybackController::streamResolved);
    connect(preloader_, &Preloader::trackUnavailable, this, &PlaybackController::setUnavailable);
    connect(preloader_, &Preloader::ready, this, &PlaybackController::prepareNext);
    connect(preloader_, &Preloader::progressChanged, this, [this]() { updateBuffered(); });

    connect(audioPlayer_, &AudioPlayer::endOfFile, this, [this]() { advance(1, /*wasSkip=*/false); });
    connect(audioPlayer_, &AudioPlayer::started, this, [this]() {
        preparedStartPending_ = false;
        startRetries_ = 0;
        skipStreak_ = 0;
        filledFromCache_ = false;
        reloadOnResume_ = false;
        playTimeoutTimer_->stop();
        emit loadingChanged(false);
        playing_ = true;
        emit playingChanged(true);
        updatePreloadWindow();
    });
    connect(audioPlayer_, &AudioPlayer::failed, this, [this](const QString& message, AudioPlayer::Failure failure) {
        handleStartFailure(message, QStringLiteral("stream"), failure);
    });
    connect(audioPlayer_, &AudioPlayer::positionChanged, this, [this](qint64 posMs, qint64 durMs) {
        lastKnownPositionMs_ = posMs;
        const bool newDuration = durMs != lastKnownDurationMs_;
        lastKnownDurationMs_ = durMs;
        emit positionChanged(posMs, durMs);
        if (newDuration)
            updateBuffered();
    });
    connect(audioPlayer_, &AudioPlayer::bufferedChanged, this, [this](qint64 bufferedMs) {
        mpvBufferedMs_ = bufferedMs;
        updateBuffered();
    });
    connect(audioPlayer_, &AudioPlayer::prepared, this, [this]() { preparedReady_ = true; });

    playTimeoutTimer_ = new QTimer(this);
    playTimeoutTimer_->setSingleShot(true);
    connect(playTimeoutTimer_, &QTimer::timeout, this, [this]() {
        handleStartFailure(QStringLiteral("Timed out waiting for the track to start"), QStringLiteral("timeout"));
    });
    sourceWaitTimer_ = new QTimer(this);
    sourceWaitTimer_->setSingleShot(true);
    connect(sourceWaitTimer_, &QTimer::timeout, this, [this]() {
        const QString sourceId = awaitedSourceId_;
        clearAwaited();
        updatePreloadWindow();
        emit loadingChanged(false);
        reportError(sourceId, QStringLiteral("unavailable"), QStringLiteral("Source is unavailable"));
    });
    connect(&sourceManager_, &Rpc::SourceManager::mediaVolumeLeaving, this, [this](const QString& path) {
        if (!audioPlayer_->usesFilesUnder(path))
            return;
        qCInfo(lcPlayback) << "releasing playback on a volume being unmounted:" << path;
        dropCurrentTrack(/*immediate=*/true);
        emit halted();
    });
    // The moment a source answers, not once it has listed its playlists.
    connect(&sourceManager_, &Rpc::SourceManager::sourceReady, this,
        [this](Rpc::RpcClient* client) { sourceCameUp(client->sourceId()); });
}

PlaybackController::~PlaybackController() = default;

void PlaybackController::setStartTimeout(int ms) { startTimeoutMs_ = ms; }

int PlaybackController::startTimeoutFor(int index) const
{
    if (startTimeoutProvider_ && index >= 0 && index < queue_.size())
        return startTimeoutProvider_(queue_[index].sourceId);
    return startTimeoutMs_;
}

void PlaybackController::setStreamRouteProvider(StreamRouteProvider provider)
{
    streamRouteProvider_ = std::move(provider);
    preloader_->setRouteProvider(streamRouteProvider_);
}

void PlaybackController::setDownloadConnectionsProvider(DownloadConnectionsProvider provider)
{
    preloader_->setConnectionsProvider(std::move(provider));
}

void PlaybackController::setPreloadDepth(int playlistTracks, int radioTracks)
{
    playlistPreloadDepth_ = qMax(0, playlistTracks);
    radioPreloadDepth_ = qMax(0, radioTracks);
    updatePreloadWindow();
}

Rpc::Task<StreamDescriptor> PlaybackController::resolveStreamAsync(
    QPointer<Rpc::RpcClient> client, int requestId, QString trackId)
{
    if (!client)
        throw std::runtime_error("the source is gone");
    ResolveStreamParams params { trackId };
    ResolveStreamResult result = co_await client->callWithId<ResolveStreamResult>(
        requestId, QStringLiteral("playback.resolveStream"), params.toJson(), 20000);
    co_return result.stream;
}

qint64 PlaybackController::positionMs() const
{
    return hasCurrentTrack() ? std::clamp(lastKnownPositionMs_, qint64(0), qint64(currentTrack().durationMs)) : 0;
}

QueueEntry PlaybackController::newQueueEntry(QueueEntry entry)
{
    static std::atomic<quint64> lastUid { 0 };
    entry.uid = lastUid.fetch_add(1, std::memory_order_relaxed) + 1;
    return entry;
}

void PlaybackController::resetQueueEdits()
{
    queueEdited_ = false;
    removedPlaylistEntries_.clear();
    removedRadioTracks_.clear();
    skipStreak_ = 0;
}

int PlaybackController::queueIndexForUid(quint64 uid) const
{
    for (int i = 0; i < queue_.size(); ++i) {
        if (queue_[i].uid == uid)
            return i;
    }
    return -1;
}

bool PlaybackController::isPinned(int index) const
{
    return index == index_ || index == startingIndex_ || index == awaitedIndex_;
}

bool PlaybackController::canEditQueueIndex(int index) const
{
    return index >= 0 && index < queue_.size() && !isPinned(index);
}

QVector<int> PlaybackController::playOrder() const
{
    if (shuffleActive() && order_.size() == queue_.size())
        return order_;
    QVector<int> order(queue_.size());
    std::iota(order.begin(), order.end(), 0);
    return order;
}

bool PlaybackController::removeFromQueue(quint64 uid)
{
    const int removed = queueIndexForUid(uid);
    if (!canEditQueueIndex(removed))
        return false;

    const QueueEntry& entry = std::as_const(queue_)[removed];
    if (waveMode_) {
        removedRadioTracks_.insert(trackKey(entry.sourceId, entry.track.id));
    } else if (!isUserQueued(entry)) {
        auto& removedEntries = removedPlaylistEntries_[trackKey(entry.sourceId, entry.track.id)];
        removedEntries.insert(std::lower_bound(removedEntries.begin(), removedEntries.end(), uid), uid);
    }
    queueEdited_ = true;
    skipStreak_ = 0;
    invalidatePrepared();
    queue_.removeAt(removed);
    const auto remap = [removed](int i) { return i > removed ? i - 1 : i; };
    index_ = remap(index_);
    startingIndex_ = remap(startingIndex_);
    awaitedIndex_ = remap(awaitedIndex_);
    if (shuffleActive()) {
        order_.removeOne(removed);
        for (int& i : order_)
            i = remap(i);
    }

    if (!hasQueue())
        emit queueAvailabilityChanged(false);
    emit queueChanged();
    updatePreloadWindow();
    return true;
}

bool PlaybackController::moveInQueue(quint64 uid, quint64 beforeUid)
{
    const int from = queueIndexForUid(uid);
    const int before = beforeUid == 0 ? int(queue_.size()) : queueIndexForUid(beforeUid);
    if (!canEditQueueIndex(from) || before < 0)
        return false;

    const bool shuffled = shuffleActive() && order_.size() == queue_.size();
    const int fromPosition = shuffled ? int(order_.indexOf(from)) : from;
    const int beforePosition = shuffled && beforeUid != 0 ? int(order_.indexOf(before)) : before;
    const int toPosition = beforePosition - (fromPosition < beforePosition ? 1 : 0);
    if (fromPosition == toPosition)
        return true;

    queueEdited_ = true;
    skipStreak_ = 0;
    invalidatePrepared();
    if (shuffled) {
        order_.move(fromPosition, toPosition);
        emit playOrderChanged();
    } else {
        queue_.move(from, toPosition);
        if (waveMode_)
            queue_[toPosition].userQueued = true;
        const auto remap = [from, toPosition](int i) {
            if (i > from && i <= toPosition)
                return i - 1;
            if (i >= toPosition && i < from)
                return i + 1;
            return i;
        };
        index_ = remap(index_);
        startingIndex_ = remap(startingIndex_);
        awaitedIndex_ = remap(awaitedIndex_);
        emit queueChanged();
    }
    updatePreloadWindow();
    return true;
}

bool PlaybackController::moveToPlayNext(quint64 uid, int fallbackIndex)
{
    const auto order = playOrder();
    const int head = playOrderHead();
    const qsizetype next = order.indexOf(head >= 0 ? head : fallbackIndex) + 1;
    return moveInQueue(uid, next < order.size() ? queue_[order[next]].uid : 0);
}

void PlaybackController::loadQueue(const QString& sourceId, const QList<Track>& tracks, int startIndex)
{
    QVector<QueueEntry> entries;
    entries.reserve(tracks.size());
    for (const Track& t : tracks)
        entries.append(QueueEntry { sourceId, t });
    loadQueue(entries, startIndex);
}

void PlaybackController::loadQueue(const QVector<QueueEntry>& entries, int startIndex)
{
    if (startIndex >= 0 && startIndex < entries.size())
        forgetUnavailable(entries[startIndex].sourceId, entries[startIndex].track.id);
    resetQueueEdits();
    invalidatePrepared();
    setWaveMode(false);
    awaitingRadioTracks_ = false;
    queue_ = entries;
    for (QueueEntry& entry : queue_)
        entry = newQueueEntry(std::move(entry));
    if (shuffleActive())
        reshuffle(startIndex);
    emit queueAvailabilityChanged(hasQueue());
    emit queueChanged();
    playIndex(startIndex);
}

void PlaybackController::replaceQueue(const QVector<QueueEntry>& entries)
{
    if (waveMode_)
        return;

    const bool hadQueue = hasQueue();
    const int oldSize = int(queue_.size());
    const int newSize = int(entries.size());

    const auto entryKey = [](const QueueEntry& entry) { return trackKey(entry.sourceId, entry.track.id); };

    // Match old playlist (non-userQueued) entries to `entries` in occurrence
    // order so duplicate tracks and user-queued entries with the same id are
    // never confused.
    QHash<QString, QVector<int>> oldByKey;
    for (int i = 0; i < oldSize; ++i) {
        if (!isUserQueued(queue_[i]))
            oldByKey[entryKey(queue_[i])].append(i);
    }
    QHash<QString, QVector<int>> newByKey;
    for (int j = 0; j < newSize; ++j)
        newByKey[entryKey(entries[j])].append(j);

    QVector<int> matchedNew(oldSize, -1);
    QSet<int> suppressed;
    for (auto it = newByKey.cbegin(); it != newByKey.cend(); ++it) {
        const QVector<int> oldIndices = oldByKey.value(it.key());
        const QVector<int>& newIndices = it.value();
        QVector<int> chosen;
        if (oldIndices.size() <= newIndices.size()) {
            chosen = oldIndices;
        } else {
            chosen.reserve(newIndices.size());
            for (int i : oldIndices) {
                if (isPinned(i) && chosen.size() < newIndices.size())
                    chosen.append(i);
            }
            for (int i : oldIndices) {
                if (!isPinned(i) && chosen.size() < newIndices.size())
                    chosen.append(i);
            }
            std::sort(chosen.begin(), chosen.end());
        }
        if (queueEdited_) {
            // Moving copies must not swap the fresh data matched to them.
            std::sort(chosen.begin(), chosen.end(), [this](int a, int b) { return queue_[a].uid < queue_[b].uid; });
        }
        const auto removed = removedPlaylistEntries_.constFind(it.key());
        const auto removedEnd
            = removed == removedPlaylistEntries_.cend() ? 0 : qMin(removed->size(), newIndices.size() - chosen.size());
        qsizetype removedPos = 0;
        qsizetype newPos = 0;
        for (int oldIdx : std::as_const(chosen)) {
            while (removedPos < removedEnd && (*removed)[removedPos] < queue_[oldIdx].uid) {
                suppressed.insert(newIndices[newPos++]);
                ++removedPos;
            }
            matchedNew[oldIdx] = newIndices[newPos++];
        }
        while (removedPos < removedEnd) {
            suppressed.insert(newIndices[newPos++]);
            ++removedPos;
        }
    }

    QVector<int> oldOfNew(newSize, -1);
    for (int i = 0; i < oldSize; ++i) {
        if (matchedNew[i] >= 0)
            oldOfNew[matchedNew[i]] = i;
    }

    QVector<QueueEntry> next;
    next.reserve(newSize + oldSize);
    QVector<int> oldToNew(oldSize, -1);
    const auto appendKept = [&](int oldIdx) {
        oldToNew[oldIdx] = int(next.size());
        const int newIdx = matchedNew[oldIdx];
        QueueEntry entry = newIdx < 0 ? queue_[oldIdx] : entries[newIdx];
        entry.uid = queue_[oldIdx].uid;
        next.append(std::move(entry));
    };
    if (queueEdited_) {
        for (int i = 0; i < oldSize; ++i) {
            if (matchedNew[i] >= 0 || isUserQueued(queue_[i]) || isPinned(i))
                appendKept(i);
        }
        for (int j = 0; j < newSize; ++j) {
            if (oldOfNew[j] < 0 && !suppressed.contains(j))
                next.append(newQueueEntry(entries[j]));
        }
    } else {
        // Keep user-queued entries and any unmatched pinned entry right after
        // the nearest earlier surviving entry in the refreshed playlist.
        QVector<int> beforeFirst;
        QVector<QVector<int>> afterNew(newSize);
        int anchor = -1;
        for (int i = 0; i < oldSize; ++i) {
            if (matchedNew[i] >= 0) {
                anchor = matchedNew[i];
            } else if (isUserQueued(queue_[i]) || isPinned(i)) {
                if (anchor < 0)
                    beforeFirst.append(i);
                else
                    afterNew[anchor].append(i);
            }
        }
        for (int oldIdx : beforeFirst)
            appendKept(oldIdx);
        for (int j = 0; j < newSize; ++j) {
            if (oldOfNew[j] >= 0)
                appendKept(oldOfNew[j]);
            else
                next.append(newQueueEntry(entries[j]));
            for (int oldIdx : afterNew[j])
                appendKept(oldIdx);
        }
    }

    const auto remap = [&](int idx) {
        return idx >= 0 && idx < oldSize ? oldToNew[idx] : -1;
    };
    const int newIndex = remap(index_);
    const int newStarting = remap(startingIndex_);
    const int newAwaited = remap(awaitedIndex_);

    invalidatePrepared();
    queue_ = std::move(next);
    index_ = newIndex;
    startingIndex_ = newStarting;
    awaitedIndex_ = newAwaited;

    if (shuffleActive()) {
        const int head = hasCurrentTrack() ? index_ : (startingIndex_ >= 0 ? startingIndex_ : awaitedIndex_);
        if (head < 0 && order_.isEmpty()) {
            // Idle and not shuffled yet (restoreQueue()): it stays so.
        } else if (order_.size() != oldSize) {
            reshuffle(head);
        } else {
            QVector<int> newOrder;
            newOrder.reserve(queue_.size());
            QVector<bool> inOrder(queue_.size(), false);
            for (int oldIdx : std::as_const(order_)) {
                const int mapped = oldToNew[oldIdx];
                if (mapped >= 0) {
                    newOrder.append(mapped);
                    inOrder[mapped] = true;
                }
            }
            if (queueEdited_) {
                for (int i = 0; i < queue_.size(); ++i) {
                    if (!inOrder[i])
                        newOrder.append(i);
                }
            } else {
                const int headPos = head >= 0 ? int(newOrder.indexOf(head)) : -1;
                int tailStart = headPos + 1;
                while (tailStart < newOrder.size() && isUserQueued(queue_[newOrder[tailStart]]))
                    ++tailStart;
                for (int i = 0; i < queue_.size(); ++i) {
                    if (inOrder[i])
                        continue;
                    const int pos = QRandomGenerator::global()->bounded(tailStart, int(newOrder.size()) + 1);
                    newOrder.insert(pos, i);
                }
            }
            order_ = std::move(newOrder);
        }
    }

    if (hadQueue != hasQueue())
        emit queueAvailabilityChanged(hasQueue());
    emit queueChanged();
    if (hasCurrentTrack() || isStarting())
        updatePreloadWindow();
}

void PlaybackController::reportError(const QString& sourceId, const QString& reason, const QString& message)
{
    emit failed(sourceId, reason);
    if (reason == QStringLiteral("offline"))
        emit offlineNotice(message);
    else
        emit errorOccurred(message);
}

void PlaybackController::handleStartFailure(const QString& message, const QString& reason, AudioPlayer::Failure failure)
{
    preparedStartPending_ = false;
    // Without an audio output (the sound server gone, the device unplugged)
    // every track fails alike, and at once: retrying, or going on to the
    // next downloaded track, would run through the whole queue in a moment
    // and leave the listener far from where they were. Paused on this
    // track instead; Play tries it again.
    if (failure == AudioPlayer::Failure::Output) {
        startRetries_ = 0;
        invalidatePrepared(); // or mpv goes on to the queued track, to fail again
        const QString sourceId = hasCurrentTrack() ? currentSourceId() : QString();
        stopAfterFailure();
        reportError(sourceId, QStringLiteral("audio_output"), tr("Can't open the audio output"));
        return;
    }
    // A cached file that won't play is no use to anyone: the retry
    // downloads the track anew. Only when it is the file that's at fault,
    // though — a start that was merely slow (a busy machine at login) says
    // nothing about it, and the retry plays it from the disk again.
    if (failure == AudioPlayer::Failure::File && hasCurrentTrack()
        && preloader_->isCached(currentSourceId(), currentTrack().id))
        preloader_->discard(currentSourceId(), currentTrack().id);
    if (hasCurrentTrack() && startRetries_ < kMaxStartRetries) {
        ++startRetries_;
        qCDebug(lcPlayback) << "track didn't start, resolving it again:" << message;
        playIndex(index_, /*isRetry=*/true);
        return;
    }
    startRetries_ = 0;
    const QString sourceId = hasCurrentTrack() ? currentSourceId() : QString();
    // Tried enough: rather than stand still, go on to a track that needs
    // no source — one that is downloaded.
    const int next = hasCurrentTrack() ? nextPlayableAfter(index_, /*downloadedOnly=*/true) : -1;
    if (next >= 0) {
        reportError(sourceId, reason, message);
        ++skipStreak_;
        qCDebug(lcPlayback) << "giving up on the track, playing the next downloaded one:" << next;
        playIndex(next);
        return;
    }
    stopAfterFailure();
    reportError(sourceId, reason, message);
}

void PlaybackController::stopAfterFailure()
{
    playTimeoutTimer_->stop();
    emit loadingChanged(false);
    // Shown as paused, and Play loads the track again rather than resuming
    // an mpv with nothing in it.
    reloadOnResume_ = hasCurrentTrack();
    if (playing_) {
        playing_ = false;
        emit playingChanged(false);
    }
}

void PlaybackController::setUnavailable(const QString& sourceId, const QString& trackId)
{
    unavailable_.insert(trackKey(sourceId, trackId), QDateTime::currentMSecsSinceEpoch());
    emit trackUnavailable(sourceId, trackId);
}

bool PlaybackController::isUnavailable(const QString& sourceId, const QString& trackId) const
{
    const auto it = unavailable_.constFind(trackKey(sourceId, trackId));
    return it != unavailable_.constEnd() && QDateTime::currentMSecsSinceEpoch() - it.value() < kUnavailableForMs;
}

void PlaybackController::forgetUnavailable(const QString& sourceId, const QString& trackId)
{
    if (unavailable_.remove(trackKey(sourceId, trackId)) > 0)
        emit trackAvailableAgain(sourceId, trackId);
}

int PlaybackController::nextPlayableAfter(int from, bool downloadedOnly) const
{
    const int count = int(queue_.size());
    if (skipStreak_ >= count)
        return -1;
    int next = from;
    for (int step = 0; step < count; ++step) {
        next = peekNext(next);
        if (next < 0 || next == from)
            return -1;
        const QueueEntry& entry = queue_[next];
        if (isUnavailable(entry.sourceId, entry.track.id))
            continue;
        if (downloadedOnly && entry.localInput.isEmpty() && !preloader_->isCached(entry.sourceId, entry.track.id))
            continue;
        return next;
    }
    return -1;
}

bool PlaybackController::handleTrackError(const QString& sourceId, const QJsonObject& data, const QString& message)
{
    const QString reason = data.value(QStringLiteral("reason")).toString();
    const QString trackId = data.value(QStringLiteral("trackId")).toString();
    if (reason.isEmpty() || trackId.isEmpty())
        return false;
    const bool unavailable = reason == QStringLiteral("unavailable");
    const bool offline = reason == QStringLiteral("offline");
    const bool blocked = reason == QStringLiteral("blocked");
    if (!unavailable && !offline && !blocked)
        return false;
    // Before anything else gets resolved, whatever track this is about.
    if (blocked)
        preloader_->block(sourceId, message);
    if (offline)
        emit offlineSeen(sourceId);
    // Whatever the track is, the next time it comes up it is known.
    if (unavailable)
        setUnavailable(sourceId, trackId);

    // The error can come right behind playback.play's answer, before the
    // coroutine awaiting it has made the track current: kept till then.
    if (startingIndex_ >= 0 && startingIndex_ < queue_.size() && queue_[startingIndex_].sourceId == sourceId
        && queue_[startingIndex_].track.id == trackId) {
        earlyTrackError_ = TrackError { sourceId, data, message };
        return true;
    }
    // Only the track being started is ours to act on: the current one,
    // with its playback.play out and no stream back yet. (Not the start
    // timer: mpv starting a prepared track stops that.)
    if (!hasCurrentTrack() || latestRequestId_ < 0 || currentStream_ || currentSourceId() != sourceId
        || currentTrack().id != trackId)
        return false;

    const int index = index_;
    const Track track = currentTrack();
    playTimeoutTimer_->stop();
    latestRequestId_ = -1;
    startRetries_ = 0;
    // Every other track of the source would be refused too, and each asked
    // for counts against the connection: paused on this one.
    if (blocked) {
        stopAfterFailure();
        reportError(sourceId, reason, message);
        return true;
    }
    int next = nextPlayableAfter(index, /*downloadedOnly=*/offline);
    if (next < 0 && offline)
        next = fillRadioFromCache(index);
    if (next >= 0) {
        ++skipStreak_;
        qCDebug(lcPlayback) << "the track can't be played (" << reason << "), going on to" << next;
        if (offline)
            emit offlineNotice(tr("No network connection: playing the next downloaded track"));
        else
            emit errorOccurred(tr("\"%1\" is unavailable, skipped").arg(track.title));
        playIndex(next);
        return true;
    }
    // Nothing to go on to; pause on this track.
    qCDebug(lcPlayback) << "the track can't be played (" << reason << "), and nothing follows it";
    stopAfterFailure();
    reportError(sourceId, offline ? QStringLiteral("offline") : QStringLiteral("unavailable_track"),
        offline ? tr("No network connection, and no downloaded track follows")
                : tr("\"%1\" is unavailable").arg(track.title));
    return true;
}

void PlaybackController::playAt(int index)
{
    reportPlayed();
    if (index >= 0 && index < queue_.size())
        forgetUnavailable(queue_[index].sourceId, queue_[index].track.id);
    startRetries_ = 0;
    skipStreak_ = 0;
    awaitingRadioTracks_ = false;
    // A queue restored unshuffled gets its order as it is first played.
    if (shuffleActive() && order_.size() != queue_.size()) {
        reshuffle(index);
        emit playOrderChanged();
    }
    // Picking another track of the queue is not a skip, whichever way it
    // goes: a skip tells a radio "not this", and the station answers by
    // replacing what's queued. Where the queue stands now the station
    // learns from the picked track's feedback.trackStarted — which is also
    // what makes it send more once little is left after it.
    playIndex(index);
}

void PlaybackController::startRadio(
    const QString& sourceId, const QString& stationId, const QList<Track>& initialTracks, int startIndex)
{
    QVector<QueueEntry> entries;
    entries.reserve(initialTracks.size());
    for (const Track& track : initialTracks)
        entries.append({ sourceId, track });
    loadRadioQueue(sourceId, stationId, std::move(entries), startIndex);
}

bool PlaybackController::continueAsRadio(const QString& sourceId, const QString& stationId, const QList<Track>& tracks)
{
    if (tracks.isEmpty() || !hasCurrentTrack() || startingIndex_ >= 0 || awaitedIndex_ >= 0)
        return false;
    QueueEntry current = queue_[index_];
    if (!current.localInput.isEmpty() || current.sourceId != sourceId || current.track.id != tracks.first().id)
        return false;
    resetQueueEdits();
    invalidatePrepared();
    setWaveMode(true);
    awaitingRadioTracks_ = false;
    waveSourceId_ = sourceId;
    waveStationId_ = stationId;
    // The station's own now, however it was queued before.
    current.userQueued = false;
    QVector<QueueEntry> entries { std::move(current) };
    entries.reserve(tracks.size());
    for (qsizetype i = 1; i < tracks.size(); ++i)
        entries.append(newQueueEntry({ sourceId, tracks[i] }));
    queue_ = std::move(entries);
    index_ = 0;
    emit queueChanged();
    reportCurrentToStation();
    updatePreloadWindow();
    resumeCurrent();
    return true;
}

void PlaybackController::loadRadioQueue(
    const QString& sourceId, const QString& stationId, QVector<QueueEntry> entries, int startIndex)
{
    resetQueueEdits();
    invalidatePrepared();
    setWaveMode(true);
    awaitingRadioTracks_ = false;
    waveSourceId_ = sourceId;
    waveStationId_ = stationId;
    for (QueueEntry& entry : entries)
        entry = newQueueEntry(std::move(entry));
    queue_ = std::move(entries);
    emit queueAvailabilityChanged(hasQueue());
    emit queueChanged();
    playIndex(startIndex);
}

void PlaybackController::restoreQueue(QVector<QueueEntry> entries, const QString& radioSourceId)
{
    if (hasQueue() || entries.isEmpty())
        return;
    resetQueueEdits();
    invalidatePrepared();
    setWaveMode(!radioSourceId.isEmpty());
    awaitingRadioTracks_ = false;
    waveSourceId_ = radioSourceId;
    waveStationId_.clear();
    for (QueueEntry& entry : entries)
        entry = newQueueEntry(std::move(entry));
    queue_ = std::move(entries);
    emit queueAvailabilityChanged(true);
    emit queueChanged();
}

void PlaybackController::attachStation(const QString& sourceId, const QString& stationId, const QList<Track>& tracks)
{
    if (!awaitsStation() || sourceId != waveSourceId_ || stationId.isEmpty())
        return;
    waveStationId_ = stationId;
    preloader_->retryFailed(sourceId);
    handleTracksAdded(sourceId, TracksAddedParams { stationId, tracks, true });
    reportCurrentToStation();
}

void PlaybackController::reportCurrentToStation()
{
    if (awaitsStation() || !hasCurrentTrack() || currentSourceId() != waveSourceId_)
        return;
    const Rpc::RpcClient* client = sourceManager_.client(waveSourceId_);
    if (client == nullptr || !client->available())
        return;
    const TrackStartedParams started { currentTrack().id, queuedAfter(index_) };
    sendRadioFeedback(waveSourceId_, [started](Rpc::RpcClient& c) {
        return Rpc::feedbackTrackStarted(c, started);
    }).detach();
}

void PlaybackController::clearAwaited()
{
    awaitedIndex_ = -1;
    awaitedSourceId_.clear();
    sourceWaitTimer_->stop();
}

void PlaybackController::playAwaited()
{
    const int index = awaitedIndex_;
    const bool current = awaitedTransition_ == transitionGeneration_;
    clearAwaited();
    if (current)
        playIndex(index);
}

void PlaybackController::sourceCameUp(const QString& sourceId)
{
    // The track the user picked while this source was still starting.
    if (awaitedIndex_ >= 0 && awaitedSourceId_ == sourceId) {
        const Rpc::RpcClient* client = sourceManager_.client(sourceId);
        if (client != nullptr && client->available()) {
            playAwaited();
            return;
        }
    }
    if (!hasCurrentTrack() && startingIndex_ < 0)
        return;
    preloader_->retryFailed(sourceId);
    updatePreloadWindow();
}

void PlaybackController::insertQueueEntry(QueueEntry entry, int afterIndex, bool playImmediately)
{
    invalidatePrepared();
    const bool wasEmpty = !hasQueue();
    const bool atEnd = afterIndex < 0;
    const int insertPos = atEnd ? int(queue_.size()) : afterIndex + 1;
    entry = newQueueEntry(std::move(entry));
    const quint64 uid = entry.uid;
    queue_.insert(insertPos, std::move(entry));
    const auto remap = [insertPos](int i) { return i >= insertPos ? i + 1 : i; };
    index_ = remap(index_);
    startingIndex_ = remap(startingIndex_);
    awaitedIndex_ = remap(awaitedIndex_);
    if (shuffleActive()) {
        const qsizetype position = atEnd ? order_.size() : order_.indexOf(afterIndex) + 1;
        for (int& i : order_)
            i = remap(i);
        order_.insert(position, insertPos);
    }
    const int transition = transitionGeneration_;
    if (wasEmpty)
        emit queueAvailabilityChanged(true);
    emit queueChanged();
    // A slot may have picked another track while seeing the new queue.
    if (playImmediately && transition == transitionGeneration_) {
        const int index = queueIndexForUid(uid);
        if (index >= 0) {
            playAt(index);
            return;
        }
    }
    updatePreloadWindow();
}

void PlaybackController::handleTracksAdded(const QString& sourceId, const TracksAddedParams& params)
{
    if (!waveMode_ || sourceId != waveSourceId_ || params.stationId != waveStationId_)
        return;
    const bool hadQueue = hasQueue();
    invalidatePrepared();
    const int lastPinned = qMax(qMax(index_, startingIndex_), awaitedIndex_);
    const auto wasRemoved
        = [&](const Track& track) { return removedRadioTracks_.contains(trackKey(sourceId, track.id)); };
    if (params.replaceUpcoming.value_or(false)) {
        // The station recomputed what comes next (docs/protocol.md §7.1):
        // drop the station's own unplayed tracks after the current (or
        // starting) one, keep what the user queued, then append the new
        // sequence minus anything already in the played part.
        // What's already downloaded right after it stays too: it's there
        // to be played, the listener can skip it — and it's what is left to
        // listen to once the network is gone. Only as far ahead as tracks
        // are preloaded, though: the cache may hold many more of the queue
        // (played before, or fetched under a larger setting), and a "not
        // this" must not take that long to show.
        int keep = qMin(lastPinned, int(queue_.size()) - 1);
        const int furthest = keep + radioPreloadDepth_;
        while (keep >= 0 && keep < furthest && keep + 1 < queue_.size()
            && preloader_->isCached(queue_[keep + 1].sourceId, queue_[keep + 1].track.id))
            ++keep;
        QSet<QString> playedIds;
        for (int i = 0; i <= keep; ++i)
            playedIds.insert(queue_[i].track.id);
        QVector<QueueEntry> userQueued;
        for (int i = keep + 1; i < queue_.size(); ++i) {
            if (queue_[i].userQueued) {
                userQueued.append(queue_[i]);
                if (queue_[i].sourceId == sourceId)
                    playedIds.insert(queue_[i].track.id);
            }
        }
        queue_.resize(keep + 1);
        queue_ += userQueued;
        for (const Track& t : params.tracks) {
            if (!playedIds.contains(t.id) && !wasRemoved(t))
                queue_.append(newQueueEntry({ sourceId, t }));
        }
    } else {
        // Minus what's already queued to come: the station counts what it
        // has sent, which this queue doesn't follow (see above, and
        // queuedAfter()), so a batch can repeat a track still waiting here.
        QSet<QString> queuedIds;
        for (int i = lastPinned + 1; i < queue_.size(); ++i)
            queuedIds.insert(queue_[i].track.id);
        for (const Track& t : params.tracks) {
            if (queuedIds.contains(t.id) || wasRemoved(t))
                continue;
            queuedIds.insert(t.id);
            queue_.append(newQueueEntry({ sourceId, t }));
        }
    }
    trimRadioQueue();
    if (hadQueue != hasQueue())
        emit queueAvailabilityChanged(hasQueue());
    emit queueChanged();
    if (awaitingRadioTracks_ && index_ + 1 < queue_.size()) {
        awaitingRadioTracks_ = false;
        playIndex(index_ + 1);
    } else {
        updatePreloadWindow();
    }
}

void PlaybackController::playIndex(int index, bool isRetry) { playIndexAsync(index, isRetry).detach(); }

Rpc::Task<void> PlaybackController::playIndexAsync(int index, bool isRetry)
{
    if (index < 0 || index >= queue_.size())
        co_return;

    // A slow backend or the redirect preflight must not leave the old track
    // audible after the user has selected a new one.
    const QPointer<PlaybackController> alive(this);
    const int transition = transitionGeneration_ + 1;
    stopForTransition(index);
    if (!alive || transition != transitionGeneration_)
        co_return;
    index = startingIndex_;

    // All downloaded, or on its way already: nothing to ask the source for
    // — which is also what plays with the source or the network gone. A
    // retry takes only a file that is whole (a bad one is gone by now, see
    // handleStartFailure()): a download that just failed to start playing
    // needs a fresh stream.
    {
        const QueueEntry cached = queue_[index];
        const bool onDisk = !preloader_->readyUrl(cached.sourceId, cached.track.id).isEmpty();
        if (!cached.localInput.isEmpty() || onDisk
            || (!isRetry && preloader_->download(cached.sourceId, cached.track.id) != nullptr)) {
            qCDebug(lcPlayback) << "playing" << cached.track.id << (onDisk ? "from the cache" : "from its download");
            emit loadingChanged(true);
            if (!alive || transition != transitionGeneration_)
                co_return;
            index = startingIndex_;
            playTimeoutTimer_->start(startTimeoutFor(index));
            startingIndex_ = -1;
            becomeCurrent(index, queue_[index], isRetry);
            updatePreloadWindow();
            startCurrentAudio(std::nullopt);
            co_return;
        }
    }

    Rpc::RpcClient* client = sourceManager_.client(queue_[index].sourceId);
    if (client == nullptr || !client->available()) {
        const QString sourceId = queue_[index].sourceId;
        startingIndex_ = -1;
        // Still starting (or not yet spawned): the track plays when it is
        // up — a tap right after launch isn't lost.
        if (sourceManager_.isStarting(sourceId)) {
            qCDebug(lcPlayback) << "waiting for" << sourceId << "to start for track" << index;
            awaitedIndex_ = index;
            awaitedSourceId_ = sourceId;
            awaitedTransition_ = transitionGeneration_;
            sourceWaitTimer_->start(kSourceWaitMs);
            emit loadingChanged(true);
            if (!alive || transition != transitionGeneration_)
                co_return;
            updatePreloadWindow();
            sourceManager_.startDeferred(sourceId);
            co_return;
        }
        emit loadingChanged(false);
        reportError(sourceId, QStringLiteral("unavailable"), QStringLiteral("Source is unavailable"));
        co_return;
    }

    // Found offline before, with the system saying there is a network: asked
    // again now rather than waiting on a play that won't come.
    if (reachable_) {
        const QString sourceId = queue_[index].sourceId;
        emit loadingChanged(true);
        if (!alive || transition != transitionGeneration_)
            co_return;
        const bool reachable = co_await reachable_(sourceId);
        if (!alive || transition != transitionGeneration_)
            co_return;
        index = startingIndex_;
        if (!reachable) {
            startingIndex_ = -1;
            emit loadingChanged(false);
            goOnOffline(index, sourceId);
            co_return;
        }
        client = sourceManager_.client(sourceId);
        if (client == nullptr || !client->available()) {
            startingIndex_ = -1;
            emit loadingChanged(false);
            reportError(sourceId, QStringLiteral("unavailable"), QStringLiteral("Source is unavailable"));
            co_return;
        }
    }

    // Queue edits and refreshes remap startingIndex_ during either wait.
    // Keep the request data by value and read the current metadata on success.
    const QString sourceId = queue_[index].sourceId;
    const PlayParams params { queue_[index].track.id };
    const int id = client->allocateRequestId();
    latestRequestId_ = id;
    latestRequestSourceId_ = sourceId;
    emit loadingChanged(true);
    if (!alive || transition != transitionGeneration_)
        co_return;
    playTimeoutTimer_->start(startTimeoutFor(startingIndex_));
    // Whatever was downloading for the old track makes way now.
    updatePreloadWindow();
    if (!alive || transition != transitionGeneration_ || id != latestRequestId_)
        co_return;

    try {
        co_await client->callWithId<PlayResult>(id, QStringLiteral("playback.play"), params.toJson(), 5000);
    } catch (const Rpc::RpcCallException& e) {
        if (!alive)
            co_return;
        if (transition == transitionGeneration_ && id == latestRequestId_) {
            // Given up — a timeout included, after which a busy source may
            // still answer and send the stream. That stream is no longer
            // anyone's: taken, it would play under the current track (or,
            // with none current, read queue_[-1]).
            index = startingIndex_;
            latestRequestId_ = -1;
            startingIndex_ = -1;
            playTimeoutTimer_->stop();
            emit loadingChanged(false);
            const QString message = QString::fromStdString(e.error().message.toStdString());
            const bool blocked = e.error().data.value(QStringLiteral("reason")).toString() == QStringLiteral("blocked");
            if (blocked)
                preloader_->block(sourceId, message);
            if (e.isOffline())
                goOnOffline(index, sourceId);
            else
                reportError(sourceId, blocked ? QStringLiteral("blocked") : QStringLiteral("rejected"), message);
        }
        co_return;
    }

    if (!alive)
        co_return;

    if (transition != transitionGeneration_ || id != latestRequestId_)
        co_return;

    index = startingIndex_;
    startingIndex_ = -1;
    becomeCurrent(index, queue_[index], isRetry);
    if (earlyStreamReady_) {
        const StreamReadyParams ready = *earlyStreamReady_;
        earlyStreamReady_.reset();
        handleStreamReady(sourceId, ready);
    }
    if (earlyTrackError_) {
        const auto error = *earlyTrackError_;
        earlyTrackError_.reset();
        handleTrackError(error.sourceId, error.data, error.message);
    }
}

void PlaybackController::goOnOffline(int index, const QString& sourceId)
{
    emit offlineSeen(sourceId);
    int next = nextPlayableAfter(index, /*downloadedOnly=*/true);
    if (next < 0)
        next = fillRadioFromCache(index);
    if (next >= 0) {
        ++skipStreak_;
        qCDebug(lcPlayback) << "no network for track" << index << ", going on to" << next;
        emit offlineNotice(tr("No network connection: playing the next downloaded track"));
        playIndex(next);
        return;
    }
    stopAfterFailure();
    reportError(sourceId, QStringLiteral("offline"), tr("No network connection, and no downloaded track follows"));
}

void PlaybackController::becomeCurrent(int index, QueueEntry entry, bool isRetry)
{
    const bool wasCurrentTrack = hasCurrentTrack();
    index_ = index;
    if (!isRetry)
        playReported_ = false;
    // The queue may have grown while playback.play was in flight; the
    // trim waited for it (see trimRadioQueue()).
    const bool trimmed = trimRadioQueue();
    lastKnownPositionMs_ = 0;
    if (trimmed)
        emit queueChanged();
    if (!wasCurrentTrack)
        emit currentTrackAvailabilityChanged(true);
    if (waveMode_) {
        Rpc::RpcClient* client = sourceManager_.client(entry.sourceId);
        if (client != nullptr && client->available()) {
            const TrackStartedParams started { entry.track.id, queuedAfter(index_) };
            sendRadioFeedback(entry.sourceId, [started](Rpc::RpcClient& c) {
                return Rpc::feedbackTrackStarted(c, started);
            }).detach();
        }
    }
    if (!isRetry)
        emit trackChanged(entry.track, entry.sourceId);
    mpvBufferedMs_ = -1;
    updateBuffered(/*force=*/true);
}

void PlaybackController::handleStreamReady(const QString& sourceId, const StreamReadyParams& params)
{
    if (params.requestId != latestRequestId_ || sourceId != latestRequestSourceId_) {
        return; // superseded by a later playback.play — discard, see docs/protocol.md §11.1
    }
    emit streamResolved(sourceId, params.trackId, params.stream);
    // The source serves this connection after all.
    preloader_->unblock(sourceId);
    if (startingIndex_ >= 0) {
        earlyStreamReady_ = params;
        return;
    }
    currentStream_ = params.stream;
    updatePreloadWindow();
    startCurrentAudio(params.stream);
}

void PlaybackController::resumeAt(const QString& trackId, qint64 positionMs)
{
    resumeTrackId_ = trackId;
    resumePositionMs_ = positionMs;
}

void PlaybackController::startCurrentAudio(const std::optional<StreamDescriptor>& stream)
{
    // A stream that outlived its track has nothing to play; queue_[-1]
    // would be a crash.
    if (!hasCurrentTrack())
        return;
    // Displayed by AudioPlayer as the track identity in the OS's per-stream
    // audio widget (mpv would otherwise report itself as "mpv" playing a
    // title derived from the raw stream URL) — same "%1 — %2" convention as
    // TrayIcon::setNowPlayingTooltip.
    const QueueEntry entry = queue_[index_];
    const QString title = titleFor(entry.track);
    if (resumeTrackId_ == entry.track.id && resumePositionMs_ > 0
        && (entry.track.durationMs <= 0 || resumePositionMs_ < entry.track.durationMs - kResumeMinLeftMs))
        audioPlayer_->setStartPosition(resumePositionMs_);
    resumeTrackId_.clear();

    // Loading indicator / playTimeoutTimer_ stay active until
    // AudioPlayer::started() or failed().
    if (!entry.localInput.isEmpty()) {
        audioPlayer_->play(entry.localInput, title);
        return;
    }
    if (stream && AudioPlayer::isLocalInput(QUrl(stream->url))) {
        audioPlayer_->play(stream->url, title);
        return;
    }
    const QString file = preloader_->readyUrl(entry.sourceId, entry.track.id);
    if (!file.isEmpty()) {
        audioPlayer_->play(file, title);
        return;
    }
    if (StreamDownload* download = preloader_->download(entry.sourceId, entry.track.id)) {
        audioPlayer_->play(download, title,
            [this, source = entry.sourceId, track = entry.track.id]() -> AudioPlayer::DecodeSource {
                const QString cached = preloader_->readyUrl(source, track);
                return cached.isEmpty()
                    ? AudioPlayer::DecodeSource { { }, preloader_->download(source, track) }
                    : AudioPlayer::DecodeSource { cached, { } };
            });
        return;
    }
    if (stream) {
        // Not being downloaded (it failed before): straight from the source.
        audioPlayer_->play(stream->url, title,
            streamRouteProvider_ ? streamRouteProvider_(entry.sourceId) : std::nullopt,
            stream->headers.value_or(QMap<QString, QString> { }));
        return;
    }
    handleStartFailure(QStringLiteral("The track is no longer available"), QStringLiteral("stream"));
}

void PlaybackController::advance(int delta, bool wasSkip)
{
    startRetries_ = 0;
    skipStreak_ = 0;
    if (queue_.isEmpty())
        return;
    reportPlayed();
    // Next rejects the playing track; Previous doesn't — see playAt().
    if (delta > 0 || !wasSkip)
        sendFeedbackFinishedOrSkip(wasSkip);
    if (!wasSkip && effectiveRepeatMode() == RepeatMode::One && hasCurrentTrack()) {
        if (preparedReady_ && preparedIndex_ == index_)
            promotePrepared(index_, false);
        else
            playIndex(index_);
        return;
    }
    // Reuse the prepared index rather than stepping again: stepFrom() may
    // reshuffle when it wraps. Under Repeat One the prepared entry is the
    // current track itself, which a manual Next must skip.
    const bool preparedIsNext = preparedIndex_ >= 0 && effectiveRepeatMode() != RepeatMode::One;
    const int nextIndex = delta == 1 && preparedIsNext ? preparedIndex_ : stepFrom(delta);
    if (nextIndex >= 0) {
        if (delta == 1 && preparedReady_ && nextIndex == preparedIndex_) {
            qCDebug(lcPlayback) << "advancing to the prepared track" << nextIndex;
            promotePrepared(nextIndex, wasSkip);
        } else {
            qCDebug(lcPlayback) << "advancing to an unprepared track" << nextIndex << "prepared:" << preparedIndex_
                                << "ready:" << preparedReady_;
            playIndex(nextIndex);
        }
        return;
    }
    if (delta < 0) {
        // Before the first track: start the current one over.
        playIndex(hasCurrentTrack() ? index_ : 0);
        return;
    }
    // A radio that can't be told for more — no station yet, or none that
    // can be reached — goes on with what's on the disk.
    if (waveMode_ && (awaitsStation() || (feedbackHold_ && feedbackHold_(waveSourceId_)))) {
        const int next = fillRadioFromCache(hasCurrentTrack() ? index_ : int(queue_.size()) - 1);
        if (next >= 0) {
            playIndex(next);
            return;
        }
    }
    // A radio that never got its station: nothing will send more until the
    // source can be reached, and nothing of it is left on disk.
    if (awaitsStation()) {
        stopAfterFailure();
        reportError(hasCurrentTrack() ? currentSourceId() : QString(), QStringLiteral("offline"),
            tr("No network connection, and no downloaded track follows"));
        return;
    }
    if (waveMode_) {
        // The feedback just sent makes the station push more tracks;
        // handleTracksAdded() picks playback up from there.
        awaitingRadioTracks_ = true;
        emit loadingChanged(true);
        // Don't spin forever if the station has nothing more to send.
        const int generation = ++radioWaitGeneration_;
        QTimer::singleShot(15000, this, [this, generation]() {
            if (!awaitingRadioTracks_ || generation != radioWaitGeneration_)
                return;
            awaitingRadioTracks_ = false;
            emit loadingChanged(false);
            // Nothing came — the network may have gone quietly: the disk, then.
            const int next = fillRadioFromCache(hasCurrentTrack() ? index_ : int(queue_.size()) - 1);
            if (next >= 0) {
                playIndex(next);
                return;
            }
            reportError(hasCurrentTrack() ? currentSourceId() : QString(), QStringLiteral("station_empty"),
                QStringLiteral("The station sent no more tracks"));
        });
        return;
    }
    // The end of the list: a finished last track stops playback; Next
    // there has nowhere to go.
    if (!wasSkip)
        stop();
}

int PlaybackController::peekNext(int from) const
{
    const int count = int(queue_.size());
    if (from < 0 || from >= count)
        return -1;
    if (shuffleActive() && order_.size() == count) {
        const int pos = int(order_.indexOf(from));
        return pos >= 0 && pos + 1 < count ? order_[pos + 1] : -1;
    }
    if (from + 1 < count)
        return from + 1;
    return effectiveRepeatMode() == RepeatMode::All ? 0 : -1;
}

int PlaybackController::neighborIndex(int delta) const
{
    if (delta > 0 && preparedIndex_ >= 0 && effectiveRepeatMode() != RepeatMode::One)
        return preparedIndex_;
    const int count = int(queue_.size());
    if (!hasCurrentTrack())
        return -1;
    if (shuffleActive() && order_.size() == count) {
        const int position = int(order_.indexOf(index_)) + delta;
        return position >= 0 && position < count ? order_[position] : -1;
    }
    const int index = index_ + delta;
    if (index >= 0 && index < count)
        return index;
    return effectiveRepeatMode() == RepeatMode::All ? (index + count) % count : -1;
}

int PlaybackController::stepFrom(int delta)
{
    const int count = int(queue_.size());
    if (count == 0)
        return -1;
    const bool wrap = effectiveRepeatMode() == RepeatMode::All;
    if (shuffleActive() && order_.size() == count) {
        const int pos = hasCurrentTrack() ? int(order_.indexOf(index_)) : -1;
        const int nextPos = pos + delta;
        if (nextPos >= 0 && nextPos < count)
            return order_[nextPos];
        if (!wrap)
            return -1;
        if (nextPos >= count) {
            // Another round, in a new order.
            reshuffle(-1);
            if (count > 1 && order_.first() == index_)
                std::swap(order_[0], order_[count - 1]);
            const quint64 firstUid = queue_[order_.first()].uid;
            emit playOrderChanged();
            return queueIndexForUid(firstUid);
        }
        return order_.last();
    }
    const int nextIndex = (hasCurrentTrack() ? index_ : -1) + delta;
    if (nextIndex >= 0 && nextIndex < count)
        return nextIndex;
    if (!wrap)
        return -1;
    return nextIndex < 0 ? count - 1 : 0;
}

void PlaybackController::reshuffle(int first)
{
    order_.clear();
    for (int i = 0; i < queue_.size(); ++i) {
        if (i != first)
            order_.append(i);
    }
    std::shuffle(order_.begin(), order_.end(), *QRandomGenerator::global());
    if (first >= 0 && first < queue_.size())
        order_.prepend(first);
}

void PlaybackController::setShuffle(bool on)
{
    if (shuffle_ == on)
        return;
    const bool wasActive = shuffleActive();
    shuffle_ = on;
    if (shuffleActive())
        reshuffle(index_); // the rest of the list shuffled after what's playing
    else
        order_.clear();
    invalidatePrepared();
    updatePreloadWindow();
    if (wasActive != shuffleActive())
        emit playOrderChanged();
    emit playModeChanged();
}

void PlaybackController::setRepeatMode(RepeatMode mode)
{
    if (repeatMode_ == mode)
        return;
    repeatMode_ = mode;
    invalidatePrepared();
    updatePreloadWindow();
    emit playModeChanged();
}

void PlaybackController::setWaveMode(bool on)
{
    order_.clear(); // rebuilt by loadQueue() once the new queue is in
    if (waveMode_ == on)
        return;
    waveMode_ = on;
    emit playModeChanged();
}

int PlaybackController::queuedAfter(int index) const { return qMax(0, int(queue_.size()) - 1 - index); }

void PlaybackController::sendFeedbackFinishedOrSkip(bool wasSkip)
{
    if (!waveMode_ || !hasCurrentTrack())
        return;
    const int playedMs = static_cast<int>(lastKnownPositionMs_);
    // The source can't be told now: it hears of it later, for its history
    // and taste — not to change what's queued.
    if (feedbackHold_ && feedbackHold_(currentSourceId())) {
        if (wasSkip)
            deferFeedback(currentSourceId(), QStringLiteral("feedback.skip"),
                SkipParams { currentTrack().id, playedMs }.toJson(), playedMs);
        else
            deferFeedback(currentSourceId(), QStringLiteral("feedback.trackFinished"),
                TrackFinishedParams { currentTrack().id, playedMs }.toJson(), playedMs);
        return;
    }
    Rpc::RpcClient* client = sourceManager_.client(currentSourceId());
    if (client == nullptr || !client->available())
        return;
    const QString sourceId = currentSourceId();
    if (wasSkip) {
        const SkipParams params { currentTrack().id, playedMs };
        sendRadioFeedback(
            sourceId, [params](Rpc::RpcClient& c) { return Rpc::feedbackSkip(c, params); },
            [this, sourceId, params]() {
                deferFeedback(sourceId, QStringLiteral("feedback.skip"), params.toJson(), params.playedMs);
            })
            .detach();
    } else {
        const TrackFinishedParams params { currentTrack().id, playedMs, queuedAfter(index_) };
        sendRadioFeedback(
            sourceId, [params](Rpc::RpcClient& c) { return Rpc::feedbackTrackFinished(c, params); },
            [this, sourceId, params]() {
                // Late, it changes nothing queued: no count to go by.
                TrackFinishedParams late = params;
                late.queuedAfter.reset();
                deferFeedback(sourceId, QStringLiteral("feedback.trackFinished"), late.toJson(), params.playedMs);
            })
            .detach();
    }
}

int PlaybackController::fillRadioFromCache(int from)
{
    if (!waveMode_ || !offlineRadio_ || filledFromCache_ || from < 0 || from >= queue_.size())
        return -1;
    QList<Track> tracks = offlineRadio_(waveSourceId_, kOfflineRadioBatch);
    tracks.removeIf(
        [this](const Track& track) { return removedRadioTracks_.contains(trackKey(waveSourceId_, track.id)); });
    if (tracks.isEmpty())
        return -1;
    filledFromCache_ = true;
    qCInfo(lcPlayback) << "the radio goes on with" << tracks.size() << "downloaded tracks";
    invalidatePrepared();
    for (const Track& track : tracks)
        queue_.append(newQueueEntry({ waveSourceId_, track }));
    // The trim drops from the front: `from` moves with it.
    const int before = index_;
    trimRadioQueue();
    if (before >= 0 && index_ >= 0)
        from -= before - index_;
    emit queueChanged();
    emit offlineNotice(tr("No network connection: playing downloaded tracks"));
    return nextPlayableAfter(from, /*downloadedOnly=*/true);
}

void PlaybackController::deferFeedback(const QString& sourceId, const QString& method, QJsonObject params, int playedMs)
{
    params.insert(QStringLiteral("deferred"), true);
    params.insert(
        QStringLiteral("playedAt"), QDateTime::currentDateTimeUtc().addMSecs(-qint64(playedMs)).toString(Qt::ISODate));
    emit feedbackDeferred(sourceId, method, params);
}

void PlaybackController::reportPlayed()
{
    if (waveMode_ || playReported_ || !hasCurrentTrack())
        return;
    const int playedMs = static_cast<int>(lastKnownPositionMs_);
    const int durationMs = currentTrack().durationMs;
    // The usual rule for a play that counts.
    constexpr int kCountsAfterMs = 30000;
    if (playedMs < kCountsAfterMs && (durationMs <= 0 || playedMs < durationMs / 2))
        return;
    playReported_ = true;
    emit trackPlayed(
        currentSourceId(), currentTrack(), playedMs, QDateTime::currentDateTimeUtc().addMSecs(-qint64(playedMs)));
}

Rpc::Task<void> PlaybackController::sendRadioFeedback(
    QString sourceId, std::function<Rpc::Task<void>(Rpc::RpcClient&)> send, std::function<void()> deferOffline)
{
    const Rpc::Sequence::Turn turn = co_await radioFeedback_.turn();
    // Waiting for its turn, the source may have gone.
    Rpc::RpcClient* client = sourceManager_.client(sourceId);
    if (client == nullptr || !client->available())
        co_return;
    const QPointer<PlaybackController> alive(this);
    try {
        co_await send(*client);
    } catch (const Rpc::RpcCallException& e) {
        qCDebug(lcPlayback) << "radio feedback failed:" << e.what();
        // No network as it went: kept, to be sent later.
        if (alive && e.isOffline()) {
            emit offlineSeen(sourceId);
            if (deferOffline)
                deferOffline();
        }
    } catch (const std::exception& e) {
        qCDebug(lcPlayback) << "radio feedback failed:" << e.what();
    }
}

void PlaybackController::togglePause()
{
    if (!hasCurrentTrack())
        return;
    if (reloadOnResume_) {
        reloadOnResume_ = false;
        playIndex(index_);
        return;
    }
    if (playing_) {
        audioPlayer_->pause();
        playing_ = false;
    } else {
        audioPlayer_->resume();
        playing_ = true;
    }
    emit playingChanged(playing_);
    if (playing_)
        prepareNext();
    else
        emit halted();
}

void PlaybackController::resumeCurrent()
{
    if (!playing_ && !isStarting() && !playTimeoutTimer_->isActive())
        togglePause();
}

void PlaybackController::stop()
{
    dropCurrentTrack();
    emit halted();
}

void PlaybackController::dropCurrentTrack(bool immediate)
{
    reportPlayed();
    stopForTransition(-1, immediate);
    // Discards any in-flight playback.play this stop() interrupts —
    // without this, a track/streamReady that arrives after index_ is
    // reset below would pass handleStreamReady()'s requestId check (it's
    // still "the latest" — nothing superseded it, the user just stopped)
    // and then dereference queue_[index_] at index_ == -1.
    startingIndex_ = -1;
    if (awaitingRadioTracks_) {
        awaitingRadioTracks_ = false;
    }
    emit loadingChanged(false);
    const bool hadCurrentTrack = hasCurrentTrack();
    index_ = -1; // the current track becomes undefined — see hasCurrentTrack()
    lastKnownPositionMs_ = 0;
    if (hadCurrentTrack)
        emit currentTrackAvailabilityChanged(false);
    updatePreloadWindow();
}

void PlaybackController::stopForTransition(int nextStartingIndex, bool immediate)
{
    preparedStartPending_ = false;
    reloadOnResume_ = false;
    ++transitionGeneration_;
    if (immediate) {
        // AudioPlayer drops pending loads itself before stopping mpv.
        preparedIndex_ = -1;
        preparedReady_ = false;
    } else {
        invalidatePrepared();
    }
    audioPlayer_->stop(immediate);
    playTimeoutTimer_->stop();
    clearAwaited();
    latestRequestId_ = -1;
    startingIndex_ = nextStartingIndex;
    earlyStreamReady_.reset();
    earlyTrackError_.reset();
    currentStream_.reset();
    if (playing_) {
        playing_ = false;
        emit playingChanged(false);
    }
}

QString PlaybackController::titleFor(const Track& track) const
{
    if (track.artists.isEmpty())
        return track.title;
    QStringList artists;
    for (const auto& artist : track.artists)
        artists.append(artist.name);
    return QStringLiteral("%1 — %2").arg(track.title, artists.join(QStringLiteral(", ")));
}

void PlaybackController::invalidatePrepared()
{
    preparedIndex_ = -1;
    preparedReady_ = false;
    audioPlayer_->clearPrepared();
}

bool PlaybackController::trimRadioQueue()
{
    // Once the starting track becomes current, it can anchor the trim.
    if (!waveMode_ || startingIndex_ >= 0 || index_ < 0)
        return false;
    const int firstPinned = awaitedIndex_ < 0 ? index_ : qMin(index_, awaitedIndex_);
    const int drop = qMin(int(queue_.size()) - kMaxRadioQueue, firstPinned);
    if (drop <= 0)
        return false;
    invalidatePrepared();
    queue_.remove(0, drop);
    index_ -= drop;
    if (awaitedIndex_ >= 0)
        awaitedIndex_ -= drop;
    return true;
}

int PlaybackController::playOrderHead() const
{
    return startingIndex_ >= 0 ? startingIndex_ : (awaitedIndex_ >= 0 ? awaitedIndex_ : index_);
}

void PlaybackController::updatePreloadWindow()
{
    // While a track is starting it is already the one that matters: the
    // old one's downloads would only get in its way.
    const int head = playOrderHead();
    if (head < 0 || head >= queue_.size()) {
        preloader_->setWindow({ });
        return;
    }
    const auto itemFor = [this](int index) {
        const QueueEntry& entry = queue_[index];
        // A source without a network has files of its own: nothing to
        // download for them.
        const Rpc::RpcClient* client = sourceManager_.client(entry.sourceId);
        const bool direct = !entry.localInput.isEmpty();
        const bool local = direct || (client != nullptr && client->available() && !client->usesNetwork());
        return Preloader::Item { entry.sourceId, entry.track.id, titleFor(entry.track), std::nullopt, !direct, local };
    };
    QVector<Preloader::Item> items;
    QVector<QueueEntry> entries { queue_[head] };
    Preloader::Item current = itemFor(head);
    // Its stream comes from playback.play, not from the Preloader asking.
    current.resolve = false;
    if (head == index_ && startingIndex_ < 0)
        current.stream = currentStream_;
    items.append(current);

    const int depth = waveMode_ ? radioPreloadDepth_ : playlistPreloadDepth_;
    // A source's own files are not preloaded and take nothing of `depth`.
    // Only the one that follows is kept in the window — so that it is queued
    // in mpv for a start without a gap — and the walk is bounded, as a
    // queue of them is as long as a library.
    QSet<int> seen { head };
    int networked = 0;
    int examined = 0;
    const int maxExamined = 2 * depth + 2;
    if (effectiveRepeatMode() != RepeatMode::One) {
        for (int index = peekNext(head); index >= 0 && examined < maxExamined && !seen.contains(index);
            index = peekNext(index)) {
            seen.insert(index);
            ++examined;
            const Preloader::Item item = itemFor(index);
            if (item.local) {
                if (examined == 1) {
                    items.append(item);
                    entries.append(queue_[index]);
                }
                continue;
            }
            if (networked >= depth)
                break;
            ++networked;
            items.append(item);
            entries.append(queue_[index]);
        }
    }
    preloader_->setWindow(items);
    prepareNext();
    emit preloadWindowChanged(entries);
}

void PlaybackController::updateBuffered(bool force)
{
    if (!hasCurrentTrack())
        return;
    const QueueEntry& entry = queue_[index_];
    // The track's own length where it says one: mpv's is still the previous
    // track's for a moment after a change.
    const qint64 durationMs = entry.track.durationMs > 0 ? qint64(entry.track.durationMs) : lastKnownDurationMs_;

    // What our own download has got — not what mpv has read ahead of the
    // playhead, which for a file on disk is a second or two however much of
    // the track is there.
    qint64 bufferedMs = mpvBufferedMs_;
    if (preloader_->isCached(entry.sourceId, entry.track.id)) {
        bufferedMs = durationMs;
    } else if (const StreamDownload* download = preloader_->download(entry.sourceId, entry.track.id)) {
        // Bytes for time: close enough for a mark on the seek bar.
        bufferedMs = download->totalLength() > 0
            ? qint64(double(durationMs) * double(download->bytesAvailable()) / double(download->totalLength()))
            : 0;
    } else if (!preloader_->readyPath(entry.sourceId, entry.track.id).isEmpty()) {
        bufferedMs = -1; // the source's own file: nothing is downloaded
    }

    // It moves with every packet; a quarter second is finer than a slider
    // pixel anyway. The end is always told, so the bar fills up whole.
    const bool reachedEnd = bufferedMs >= durationMs && shownBufferedMs_ < durationMs;
    if (!force && !reachedEnd && (bufferedMs < 0) == (shownBufferedMs_ < 0)
        && qAbs(bufferedMs - shownBufferedMs_) < 250)
        return;
    shownBufferedMs_ = bufferedMs;
    emit bufferedChanged(bufferedMs);
}

void PlaybackController::prepareNext()
{
    // Only behind a track mpv actually has: a file appended to an empty
    // playlist would start playing.
    if (!playing_ || !hasCurrentTrack() || preparedIndex_ >= 0)
        return;
    const int nextIndex = effectiveRepeatMode() == RepeatMode::One ? index_ : peekNext(index_);
    if (nextIndex < 0 || nextIndex >= queue_.size())
        return;
    const QueueEntry& entry = queue_[nextIndex];
    const QString file
        = entry.localInput.isEmpty() ? preloader_->readyUrl(entry.sourceId, entry.track.id) : entry.localInput;
    if (file.isEmpty())
        return;
    qCDebug(lcPlayback) << "the next track is downloaded, queued in mpv:" << nextIndex << entry.track.id;
    preparedIndex_ = nextIndex;
    audioPlayer_->prepare(file, titleFor(entry.track));
}

void PlaybackController::promotePrepared(int nextIndex, bool manual)
{
    const bool hadCurrentTrack = hasCurrentTrack();
    audioPlayer_->usePrepared(manual);
    index_ = nextIndex;
    playReported_ = false;
    lastKnownPositionMs_ = 0;
    preparedIndex_ = -1;
    preparedReady_ = false;
    preparedStartPending_ = true;
    currentStream_.reset();
    emit loadingChanged(true);
    playTimeoutTimer_->start(startTimeoutFor(nextIndex));
    if (playing_) {
        playing_ = false;
        emit playingChanged(false);
    }
    if (!hadCurrentTrack)
        emit currentTrackAvailabilityChanged(true);
    const QueueEntry entry = queue_[index_];
    if (waveMode_) {
        if (sourceManager_.client(entry.sourceId) != nullptr) {
            const TrackStartedParams params { entry.track.id, queuedAfter(index_) };
            sendRadioFeedback(entry.sourceId, [params](Rpc::RpcClient& c) {
                return Rpc::feedbackTrackStarted(c, params);
            }).detach();
        }
    }
    emit trackChanged(entry.track, entry.sourceId);
    mpvBufferedMs_ = -1;
    updateBuffered(/*force=*/true);
}

void PlaybackController::next() { advance(1, /*wasSkip=*/true); }

void PlaybackController::previous() { advance(-1, /*wasSkip=*/true); }

void PlaybackController::seek(qint64 positionMs)
{
    if (!hasCurrentTrack())
        return;
    positionMs = std::clamp(positionMs, qint64(0), qint64(currentTrack().durationMs));
    audioPlayer_->seek(positionMs);
    lastKnownPositionMs_ = positionMs;
    emit positionChanged(positionMs, currentTrack().durationMs);
    emit seeked(positionMs);
}

void PlaybackController::setVolume(int volume0To100) { audioPlayer_->setVolume(volume0To100); }

void PlaybackController::setDucked(bool ducked) { audioPlayer_->setDucked(ducked); }

void PlaybackController::setEdges(int fadeMs, int settleMs) { audioPlayer_->setEdges(fadeMs, settleMs); }

void PlaybackController::setOutput(const QByteArray& output, int openslesFramesPerEnqueue)
{
    audioPlayer_->setOutput(output, openslesFramesPerEnqueue);
}

#ifdef Q_OS_ANDROID
void PlaybackController::setAudioSession(int sessionId) { audioPlayer_->setAudioSession(sessionId); }
#endif

void PlaybackController::setLevelsEnabled(bool enabled) { audioPlayer_->setLevelsEnabled(enabled); }

QVector<LevelReading> PlaybackController::takeLevels()
{
    return playing_ ? audioPlayer_->takeLevels() : QVector<LevelReading> { };
}

} // namespace Playback
