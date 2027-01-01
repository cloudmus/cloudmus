#include "ActiveTracks.h"

#include <utility>

#include "ActivePlaylist.h"
#include "PlaybackController.h"

namespace ViewModel {

ActiveTracks::ActiveTracks(ActivePlaylist& activePlaylist, Playback::PlaybackController& playback,
    Library::TrackStates& trackStates, Preload& preload, Caching& caching, Covers::CoverArtCache& covers,
    QObject* parent)
    : TrackListModel(parent)
    , activePlaylist_(activePlaylist)
    , playback_(playback)
{
    setTrackStates(&trackStates);
    setPreload(&preload);
    setCaching(&caching);
    setCovers(&covers);
    connect(&activePlaylist_, &ActivePlaylist::entriesChanged, this, &ActiveTracks::refill);
    connect(&playback_, &Playback::PlaybackController::trackChanged, this, &ActiveTracks::updatePlaybackRoles);
    connect(
        &playback_, &Playback::PlaybackController::currentTrackAvailabilityChanged, this, &ActiveTracks::updatePlaybackRoles);
    connect(&playback_, &Playback::PlaybackController::loadingChanged, this, &ActiveTracks::updatePlaybackRoles);
    refill();
}

void ActiveTracks::refill()
{
    const auto entries = activePlaylist_.entries();
    QList<MixedSourceEntry> rows;
    rows.reserve(entries.size());
    for (const auto& entry : entries)
        rows.append({ entry.sourceId, entry.track, QDateTime(), entry.uid });

    const int previousSavedRow = savedRow_;
    const auto previous = std::exchange(playbackRoles_, readPlaybackRoles());
    savedRow_ = playback_.hasQueue() ? -1 : activePlaylist_.savedRow();
    if (playback_.hasQueue()) {
        updateQueueTracks(rows);
    } else {
        if (!previous.isEmpty())
            updateQueueTracks({});
        if (!rows.isEmpty() || rowCount() != 0)
            updateMixedSourceTracks(rows);
    }
    notifyPlaybackRoles(previous, previousSavedRow);
}

QHash<quint64, ActiveTracks::PlaybackRoles> ActiveTracks::readPlaybackRoles() const
{
    QHash<quint64, PlaybackRoles> roles;
    const auto& queue = playback_.queue();
    const auto order = playback_.playOrder();
    const bool hasCurrent = playback_.hasCurrentTrack();
    const int mark = hasCurrent ? activePlaylist_.currentRow() : activePlaylist_.savedRow();
    roles.reserve(queue.size());
    for (int row = 0; row < order.size(); ++row) {
        const int index = order[row];
        roles.insert(queue[index].uid, { row == mark, hasCurrent && row < mark, playback_.canEditQueueIndex(index) });
    }
    return roles;
}

void ActiveTracks::updatePlaybackRoles()
{
    const auto previous = std::exchange(playbackRoles_, readPlaybackRoles());
    const int previousSavedRow = std::exchange(savedRow_, playback_.hasQueue() ? -1 : activePlaylist_.savedRow());
    notifyPlaybackRoles(previous, previousSavedRow);
}

void ActiveTracks::notifyPlaybackRoles(const QHash<quint64, PlaybackRoles>& previous, int previousSavedRow)
{
    // Neighbors that changed alike are told of together: a jump down the list
    // marks all it passed as played.
    int first = 0;
    QList<int> pending;
    const auto tell = [&](int end) {
        if (!pending.isEmpty())
            emit dataChanged(index(first), index(end - 1), pending);
    };
    const int count = rowCount();
    for (int row = 0; row < count; ++row) {
        const quint64 uid = uidAt(row);
        QList<int> changed;
        if (uid == 0) {
            if ((row == previousSavedRow) != (row == savedRow_))
                changed.append(IsCurrentRole);
        } else if (const auto old = previous.constFind(uid); old != previous.cend()) {
            // A newly inserted row already carries its values.
            const auto now = playbackRoles_.value(uid);
            if (old->current != now.current)
                changed.append(IsCurrentRole);
            if (old->played != now.played)
                changed.append(PlayedRole);
            if (old->editable != now.editable)
                changed.append(EditableRole);
        }
        if (changed != pending) {
            tell(row);
            first = row;
            pending = changed;
        }
    }
    tell(count);
}

QHash<int, QByteArray> ActiveTracks::roleNames() const
{
    auto names = TrackListModel::roleNames();
    names.insert(UidRole, "uid");
    names.insert(PlayedRole, "played");
    names.insert(EditableRole, "editable");
    return names;
}

QVariant ActiveTracks::data(const QModelIndex& index, int role) const
{
    const int row = index.row();
    if (!index.isValid() || row < 0 || row >= rowCount())
        return {};
    const quint64 uid = uidAt(row);
    switch (role) {
        case UidRole:
            return QVariant::fromValue(uid);
        case IsCurrentRole:
            return uid == 0 ? row == savedRow_ : playbackRoles_.value(uid).current;
        case PlayedRole:
            return playbackRoles_.value(uid).played;
        case EditableRole:
            return playbackRoles_.value(uid).editable;
        default:
            return TrackListModel::data(index, role);
    }
}

} // namespace ViewModel
