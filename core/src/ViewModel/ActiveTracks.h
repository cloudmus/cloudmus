#pragma once

#include "TrackListModel.h"

namespace Covers {
class CoverArtCache;
}
namespace Library {
class TrackStates;
}
namespace Playback {
class PlaybackController;
}

namespace ViewModel {

class ActivePlaylist;
class Caching;
class Preload;

// The active playlist's tracks as rows, kept up to date, with the one that
// plays marked: the main list of a view that has nothing else to add to it.
class ActiveTracks : public TrackListModel {
    Q_OBJECT

public:
    ActiveTracks(ActivePlaylist& activePlaylist, Playback::PlaybackController& playback,
        Library::TrackStates& trackStates, Preload& preload, Caching& caching,
        Covers::CoverArtCache& covers, QObject* parent = nullptr);

    enum QueueRole {
        UidRole = IsVideoRole + 1,
        PlayedRole,
        EditableRole,
    };

    QHash<int, QByteArray> roleNames() const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;

private:
    void refill();
    void updatePlaybackRoles();

    struct PlaybackRoles {
        bool current = false;
        bool played = false;
        bool editable = false;
    };
    QHash<quint64, PlaybackRoles> readPlaybackRoles() const;
    void notifyPlaybackRoles(const QHash<quint64, PlaybackRoles>& previous, int previousSavedRow);

    ActivePlaylist& activePlaylist_;
    Playback::PlaybackController& playback_;
    QHash<quint64, PlaybackRoles> playbackRoles_;
    int savedRow_ = -1;
};

} // namespace ViewModel
