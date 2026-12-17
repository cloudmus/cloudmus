#include "TrackListModel.h"

#include "Sources.h"

#include <QSet>
#include <QUrl>

#include <algorithm>
#include <utility>

#include "Caching.h"
#include "CoverArtCache.h"
#include "Preload.h"
#include "TrackStates.h"

namespace ViewModel {

namespace {
QString coverUrlOf(const Track& track)
{
    return track.coverUrl.value_or(track.album ? track.album->coverUrl.value_or(QString()) : QString());
}
} // namespace

TrackListModel::TrackListModel(QObject* parent)
    : QAbstractListModel(parent)
{
}

void TrackListModel::setTracks(const QString& sourceId, const QList<Track>& tracks)
{
    beginResetModel();
    sourceId_ = sourceId;
    tracks_ = QVector<Track>(tracks.begin(), tracks.end());
    mixedSourceIds_.clear();
    playedAt_.clear();
    queueUids_.clear();
    mixedSource_ = false;
    endResetModel();
}

void TrackListModel::setMixedSourceTracks(const QList<MixedSourceEntry>& entries)
{
    beginResetModel();
    sourceId_.clear();
    tracks_.clear();
    mixedSourceIds_.clear();
    playedAt_.clear();
    queueUids_.clear();
    tracks_.reserve(entries.size());
    mixedSourceIds_.reserve(entries.size());
    playedAt_.reserve(entries.size());
    for (const MixedSourceEntry& entry : entries) {
        tracks_.append(entry.track);
        mixedSourceIds_.append(entry.sourceId);
        playedAt_.append(entry.playedAt);
    }
    mixedSource_ = true;
    endResetModel();
}

void TrackListModel::updateMixedSourceTracks(const QList<MixedSourceEntry>& entries)
{
    const auto same = [&](int row, const MixedSourceEntry& entry) {
        return tracks_[row].id == entry.track.id && mixedSourceIds_[row] == entry.sourceId;
    };
    const auto removeRows = [&](int first, int last) {
        beginRemoveRows(QModelIndex(), first, last);
        tracks_.remove(first, last - first + 1);
        mixedSourceIds_.remove(first, last - first + 1);
        playedAt_.remove(first, last - first + 1);
        endRemoveRows();
    };
    // A station lets go of what it played long ago: the list starts further on.
    int start = -1;
    if (mixedSource_ && !entries.isEmpty()) {
        for (int row = 0; row < tracks_.size() && start < 0; ++row) {
            if (same(row, entries.first()))
                start = row;
        }
    }
    if (start < 0) {
        setMixedSourceTracks(entries);
        return;
    }
    if (start > 0)
        removeRows(0, start - 1);

    int head = 0;
    while (head < tracks_.size() && head < entries.size() && same(head, entries[head]))
        ++head;
    int tail = 0;
    while (tail < tracks_.size() - head && tail < entries.size() - head
        && same(tracks_.size() - 1 - tail, entries[entries.size() - 1 - tail]))
        ++tail;

    if (tracks_.size() - tail > head)
        removeRows(head, tracks_.size() - tail - 1);
    const int added = int(entries.size()) - tail - head;
    if (added > 0) {
        beginInsertRows(QModelIndex(), head, head + added - 1);
        for (int i = 0; i < added; ++i) {
            const MixedSourceEntry& entry = entries[head + i];
            tracks_.insert(head + i, entry.track);
            mixedSourceIds_.insert(head + i, entry.sourceId);
            playedAt_.insert(head + i, entry.playedAt);
        }
        endInsertRows();
    }

    refreshMixedSourceTracks(entries);
}

void TrackListModel::updateQueueTracks(const QList<MixedSourceEntry>& entries)
{
    mixedSource_ = true;
    QSet<quint64> incoming;
    for (const auto& entry : entries)
        incoming.insert(entry.uid);

    if (queueUids_.isEmpty() && !tracks_.isEmpty())
        queueUids_.fill(0, tracks_.size());
    adoptRows(entries);

    for (int last = int(queueUids_.size()) - 1; last >= 0;) {
        if (incoming.contains(queueUids_[last])) {
            --last;
            continue;
        }
        int first = last;
        while (first > 0 && !incoming.contains(queueUids_[first - 1]))
            --first;
        const int count = last - first + 1;
        beginRemoveRows({}, first, last);
        tracks_.remove(first, count);
        mixedSourceIds_.remove(first, count);
        playedAt_.remove(first, count);
        queueUids_.remove(first, count);
        endRemoveRows();
        last = first - 1;
    }

    const auto move = [this](int from, int to) {
        beginMoveRows({}, from, from, {}, to > from ? to + 1 : to);
        tracks_.move(from, to);
        mixedSourceIds_.move(from, to);
        playedAt_.move(from, to);
        queueUids_.move(from, to);
        endMoveRows();
    };

    QList<quint64> retained;
    const QSet<quint64> existing(queueUids_.cbegin(), queueUids_.cend());
    for (const auto& entry : entries) {
        if (existing.contains(entry.uid))
            retained.append(entry.uid);
    }
    // One entry moved by hand, down or up: a move of that row alone.
    if (const auto mismatch = std::mismatch(queueUids_.cbegin(), queueUids_.cend(), retained.cbegin());
        mismatch.first != queueUids_.cend()) {
        const int first = int(mismatch.first - queueUids_.cbegin());
        const int down = int(retained.indexOf(queueUids_[first], first));
        const int up = int(queueUids_.indexOf(retained[first], first));
        auto moved = queueUids_;
        moved.move(first, down);
        if (moved == retained) {
            move(first, down);
        } else {
            moved = queueUids_;
            moved.move(up, first);
            if (moved != retained) {
                // Shuffled: thousands of moves, each a packet to the mobile
                // front's other process, would say no more than a reset.
                setMixedSourceTracks(entries);
                for (const auto& entry : entries)
                    queueUids_.append(entry.uid);
                return;
            }
            move(up, first);
        }
    }

    for (int first = 0; first < entries.size();) {
        if (existing.contains(entries[first].uid)) {
            ++first;
            continue;
        }
        int end = first + 1;
        while (end < entries.size() && !existing.contains(entries[end].uid))
            ++end;
        beginInsertRows({}, first, end - 1);
        for (int row = first; row < end; ++row) {
            const auto& entry = entries[row];
            tracks_.insert(row, entry.track);
            mixedSourceIds_.insert(row, entry.sourceId);
            playedAt_.insert(row, entry.playedAt);
            queueUids_.insert(row, entry.uid);
        }
        endInsertRows();
        first = end;
    }
    refreshMixedSourceTracks(entries);
}

void TrackListModel::adoptRows(const QList<MixedSourceEntry>& entries)
{
    // The tracks listed before there was a queue become its entries: those at
    // the start and the end that are the same stay the rows they were, for a
    // view not to lose its place as playback starts.
    if (queueUids_.isEmpty()
        || std::any_of(queueUids_.cbegin(), queueUids_.cend(), [](quint64 uid) { return uid != 0; }))
        return;
    const auto same = [this, &entries](int row, int entry) {
        return tracks_[row].id == entries[entry].track.id && sourceIdAt(row) == entries[entry].sourceId;
    };
    const int rows = int(tracks_.size());
    const int size = int(entries.size());
    int head = 0;
    for (; head < rows && head < size && same(head, head); ++head)
        queueUids_[head] = entries[head].uid;
    int tail = 0;
    for (; tail < rows - head && tail < size - head && same(rows - 1 - tail, size - 1 - tail); ++tail)
        queueUids_[rows - 1 - tail] = entries[size - 1 - tail].uid;
    if (head > 0)
        emit dataChanged(index(0), index(head - 1));
    if (tail > 0)
        emit dataChanged(index(rows - tail), index(rows - 1));
}

void TrackListModel::refreshMixedSourceTracks(const QList<MixedSourceEntry>& entries)
{
    // The rows kept: told of only if there's something new to show on them.
    for (int row = 0; row < tracks_.size(); ++row) {
        const Track& fresh = entries[row].track;
        Track& kept = tracks_[row];
        const bool looksDifferent = kept.title != fresh.title || kept.durationMs != fresh.durationMs
            || kept.coverUrl != fresh.coverUrl || playedAt_[row] != entries[row].playedAt;
        kept = fresh;
        playedAt_[row] = entries[row].playedAt;
        if (looksDifferent)
            emit dataChanged(index(row), index(row));
    }
}

void TrackListModel::appendTracks(const QList<Track>& tracks)
{
    if (tracks.isEmpty())
        return;
    const int first = tracks_.size();
    beginInsertRows(QModelIndex(), first, first + tracks.size() - 1);
    for (const Track& t : tracks)
        tracks_.append(t);
    endInsertRows();
}

void TrackListModel::appendEntry(const QString& sourceId, const Track& track)
{
    const int row = tracks_.size();
    beginInsertRows(QModelIndex(), row, row);
    tracks_.append(track);
    if (mixedSource_) {
        mixedSourceIds_.append(sourceId);
        playedAt_.append(QDateTime());
    }
    endInsertRows();
}

void TrackListModel::removeFirst(const QString& sourceId, const QString& trackId)
{
    for (int row = 0; row < tracks_.size(); ++row) {
        if (tracks_[row].id != trackId || sourceIdAt(row) != sourceId)
            continue;
        beginRemoveRows(QModelIndex(), row, row);
        tracks_.removeAt(row);
        if (mixedSource_) {
            mixedSourceIds_.removeAt(row);
            playedAt_.removeAt(row);
        }
        endRemoveRows();
        return;
    }
}

void TrackListModel::clear()
{
    beginResetModel();
    sourceId_.clear();
    tracks_.clear();
    mixedSourceIds_.clear();
    playedAt_.clear();
    queueUids_.clear();
    mixedSource_ = false;
    endResetModel();
}

QString TrackListModel::sourceIdAt(int row) const { return mixedSource_ ? mixedSourceIds_[row] : sourceId_; }

void TrackListModel::setTrackStates(Library::TrackStates* states)
{
    states_ = states;
    connect(states_, &Library::TrackStates::changed, this, &TrackListModel::onStateChanged);
    connect(states_, &Library::TrackStates::bulkChanged, this, [this]() {
        if (!tracks_.isEmpty())
            emit dataChanged(index(0), index(tracks_.size() - 1),
                { LikedRole, DislikedRole, LastPlayedRole, StreamQualityRole, UnavailableRole });
    });
}

void TrackListModel::setPreload(Preload* preload)
{
    preload_ = preload;
    connect(preload_, &Preload::trackChanged, this, [this](const QString& sourceId, const QString& trackId) {
        for (int row = 0; row < tracks_.size(); ++row) {
            if (tracks_[row].id == trackId && sourceIdAt(row) == sourceId) {
                const QModelIndex idx = index(row);
                emit dataChanged(idx, idx, { CachedRole, DownloadProgressRole });
            }
        }
    });
}

void TrackListModel::setCaching(Caching* caching)
{
    caching_ = caching;
    // The cache dropped or gained something — which tracks, it doesn't say:
    // told of are the rows shown otherwise than they are now. Telling of all
    // of them had a view in another process fetch every row again, once per
    // track saved.
    connect(caching_, &Caching::tracksUsedChanged, this, [this]() {
        for (int row = 0; row < tracks_.size(); ++row) {
            const QString sourceId = sourceIdAt(row);
            const auto shown = cachedShown_.find(sourceId + QLatin1Char('\n') + tracks_[row].id);
            if (shown == cachedShown_.end())
                continue;
            const bool cached = preload_->stateFor(sourceId, tracks_[row].id) == Preload::State::Ready;
            if (cached == shown.value())
                continue;
            shown.value() = cached;
            emit dataChanged(index(row), index(row), { CachedRole });
        }
    });
}

void TrackListModel::setCovers(Covers::CoverArtCache* covers)
{
    covers_ = covers;
    connect(covers_, &Covers::CoverArtCache::pixmapReady, this, [this](const QString& url) {
        for (int row = 0; row < tracks_.size(); ++row) {
            if (coverUrlOf(tracks_[row]) == url) {
                const QModelIndex idx = index(row);
                emit dataChanged(idx, idx, { CoverFileRole });
            }
        }
    });
}

void TrackListModel::setShowSources(const Sources* sources)
{
    if (sources_ == sources)
        return;
    sources_ = sources;
    if (rowCount() > 0)
        emit dataChanged(index(0, 0), index(rowCount() - 1, 0), { SourceIconPathRole });
}

void TrackListModel::setCurrentTrack(const QString& sourceId, const QString& trackId)
{
    if (sourceId == currentSourceId_ && trackId == currentTrackId_)
        return;
    const QString oldSourceId = std::exchange(currentSourceId_, sourceId);
    const QString oldTrackId = std::exchange(currentTrackId_, trackId);
    // The rows of the one it was and the one it is, not all of them.
    if (!oldTrackId.isEmpty())
        emitForTrack(oldSourceId, oldTrackId, { IsCurrentRole });
    if (!trackId.isEmpty())
        emitForTrack(sourceId, trackId, { IsCurrentRole });
}

void TrackListModel::emitForTrack(const QString& sourceId, const QString& trackId, const QList<int>& roles)
{
    for (int row = 0; row < tracks_.size(); ++row) {
        if (tracks_[row].id == trackId && sourceIdAt(row) == sourceId) {
            const QModelIndex idx = index(row);
            emit dataChanged(idx, idx, roles);
        }
    }
}

void TrackListModel::onStateChanged(const QString& sourceId, const QString& trackId)
{
    for (int row = 0; row < tracks_.size(); ++row) {
        if (tracks_[row].id == trackId && sourceIdAt(row) == sourceId) {
            const QModelIndex idx = index(row);
            emit dataChanged(idx, idx, { LikedRole, DislikedRole, LastPlayedRole, StreamQualityRole, UnavailableRole });
        }
    }
}

int TrackListModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid())
        return 0;
    return tracks_.size();
}

QHash<int, QByteArray> TrackListModel::roleNames() const
{
    return {
        { SourceIdRole, "sourceId" },
        { SourceIconPathRole, "sourceIconPath" },
        { IsVideoRole, "isVideo" },
        { TrackIdRole, "trackId" },
        { TitleRole, "title" },
        { ArtistRole, "artist" },
        { AlbumRole, "album" },
        { DurationMsRole, "durationMs" },
        { ExplicitRole, "isExplicit" },
        { WebUrlRole, "webUrl" },
        { CoverFileRole, "coverUrl" },
        { IsCurrentRole, "isCurrent" },
        { LikedRole, "liked" },
        { DislikedRole, "disliked" },
        { UnavailableRole, "unavailable" },
        { CachedRole, "cached" },
        { DownloadProgressRole, "downloadProgress" },
        { PlayedAtRole, "playedAt" },
        { LastPlayedRole, "lastPlayedAt" },
    };
}

QVariant TrackListModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= tracks_.size())
        return { };
    const Track& t = tracks_[index.row()];
    switch (role) {
        case TrackRole:
            return QVariant::fromValue(t);
        case SourceIdRole:
            return sourceIdAt(index.row());
        case PlayedAtRole:
            return mixedSource_ ? QVariant::fromValue(playedAt_[index.row()]) : QVariant();
        case UnavailableRole:
            return states_ != nullptr && states_->state(sourceIdAt(index.row()), t.id).unavailable;
        case StreamQualityRole: {
            if (states_ == nullptr)
                return { };
            const auto quality = states_->state(sourceIdAt(index.row()), t.id).streamQuality;
            return quality.has_value() ? QVariant::fromValue(*quality) : QVariant();
        }
        case LikedRole:
        case DislikedRole:
        case LastPlayedRole: {
            if (states_ == nullptr)
                return { };
            const Library::TrackState state = states_->state(sourceIdAt(index.row()), t.id);
            if (role == LastPlayedRole)
                return state.lastPlayedAt.isValid() ? QVariant::fromValue(state.lastPlayedAt) : QVariant();
            const std::optional<bool>& flag = role == LikedRole ? state.liked : state.disliked;
            return flag.has_value() ? QVariant(*flag) : QVariant();
        }
        case CachedRole: {
            if (preload_ == nullptr)
                return { };
            const QString sourceId = sourceIdAt(index.row());
            const bool cached = preload_->stateFor(sourceId, t.id) == Preload::State::Ready;
            cachedShown_.insert(sourceId + QLatin1Char('\n') + t.id, cached);
            return cached;
        }
        case DownloadProgressRole:
            if (preload_ == nullptr
                || preload_->stateFor(sourceIdAt(index.row()), t.id) != Preload::State::Downloading)
                return { };
            return preload_->fractionFor(sourceIdAt(index.row()), t.id);
        case Qt::DisplayRole:
        case TitleRole:
            return t.title;
        case SourceIconPathRole:
            return sources_ ? sources_->iconPath(sourceIdAt(index.row())) : QString();
        case TrackIdRole:
            return t.id;
        case IsCurrentRole:
            return !currentTrackId_.isEmpty() && t.id == currentTrackId_
                && sourceIdAt(index.row()) == currentSourceId_;
        case ArtistRole: {
            QStringList names;
            for (const Artist& artist : t.artists)
                names.append(artist.name);
            return names.join(QStringLiteral(", "));
        }
        case AlbumRole:
            return t.album ? t.album->title : QString();
        case DurationMsRole:
            return t.durationMs;
        case IsVideoRole:
            return t.video.value_or(false);
        case ExplicitRole:
            return t.explicit_.value_or(false);
        case WebUrlRole:
            return t.webUrl.value_or(QString());
        case CoverFileRole: {
            if (covers_ == nullptr)
                return QString();
            const QString file = covers_->localFile(coverUrlOf(t));
            return file.isEmpty() ? QString() : QUrl::fromLocalFile(file).toString();
        }
        default:
            return { };
    }
}

} // namespace ViewModel
