#pragma once

#include <QString>

#include "Models.h"

namespace ViewModel {

inline bool playlistHasSource(const Playlist& playlist)
{
    // Search playlists can still be restored from older versions.
    return playlist.kind != QStringLiteral("search");
}

inline bool playlistIsListed(const Playlist& playlist)
{
    return playlistHasSource(playlist) && playlist.kind != QStringLiteral("album")
        && playlist.kind != QStringLiteral("artistTracks");
}

// A playlist as the app shows it: one of a source's, or History. What the
// main area has active (ViewModel::ActivePlaylist) and what the sheet has
// open are both one of these.
struct PlaylistContext {
    QString sourceId; // empty for History
    Playlist playlist;
    bool isHistory = false;

    bool isValid() const { return isHistory || !playlist.id.isEmpty(); }
    bool isRadio() const { return playlist.kind == QStringLiteral("radioStation"); }
    bool canRefresh() const { return isValid() && !isRadio() && (isHistory || playlistHasSource(playlist)); }
    bool sameAs(const PlaylistContext& other) const
    {
        return isHistory == other.isHistory && sourceId == other.sourceId && playlist.id == other.playlist.id
            && playlistHasSource(playlist) == playlistHasSource(other.playlist);
    }
};

} // namespace ViewModel
