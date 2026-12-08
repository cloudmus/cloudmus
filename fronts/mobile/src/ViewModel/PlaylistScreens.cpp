#include "PlaylistScreens.h"

#include <algorithm>

namespace ViewModel {

PlaylistScreens::PlaylistScreens(App::Core& core, QObject* parent)
    : QObject(parent)
{
    levels_.reserve(kLevels);
    artists_.reserve(kLevels);
    for (int i = 0; i < kLevels; ++i) {
        levels_.push_back(std::make_unique<PlaylistScreen>(core));
        artists_.push_back(std::make_unique<ArtistScreen>(core, *levels_.back()));
    }
}

int PlaylistScreens::levelFor(int depth) { return std::clamp(depth, 0, kLevels - 1); }

PlaylistScreen& PlaylistScreens::at(int depth) { return *levels_[size_t(levelFor(depth))]; }

ArtistScreen& PlaylistScreens::artistAt(int depth) { return *artists_[size_t(levelFor(depth))]; }

void PlaylistScreens::openArtist(int depth, const QString& sourceId, const QString& artistId, const QString& name)
{
    if (!canOpen(depth) || sourceId.isEmpty() || artistId.isEmpty())
        return;
    artistAt(depth).setFilter({});
    artistAt(depth).open().open(sourceId, artistId, name);
}

void PlaylistScreens::openAlbum(int depth, const QString& sourceId, const QString& albumId, const QString& title)
{
    Playlist album {};
    album.id = albumId;
    album.title = title;
    album.kind = QStringLiteral("album");
    openAlbum(depth, sourceId, album);
}

void PlaylistScreens::openAlbum(int depth, const QString& sourceId, const Playlist& album)
{
    if (!canOpen(depth) || sourceId.isEmpty() || album.id.isEmpty())
        return;
    if (!artistAt(depth).open().artistId().isEmpty())
        artistAt(depth).open().close();
    at(depth).openAlbum(sourceId, album);
}

void PlaylistScreens::openArtistAlbum(int fromDepth, const QString& albumId, int depth)
{
    if (!canOpen(fromDepth) || !canOpen(depth) || depth <= fromDepth)
        return;
    const OpenArtist& artist = artistAt(fromDepth).open();
    const auto& albums = artist.details().albums;
    const auto found = std::find_if(albums.cbegin(), albums.cend(),
        [&](const Playlist& album) { return album.id == albumId; });
    if (found != albums.cend())
        openAlbum(depth, artist.sourceId(), *found);
}

void PlaylistScreens::openAlbumArtist(int fromDepth, const QString& artistId, int depth)
{
    if (!canOpen(fromDepth) || !canOpen(depth) || depth <= fromDepth)
        return;
    const auto artists = at(fromDepth).albumArtists();
    const auto found = std::find_if(artists.cbegin(), artists.cend(),
        [&](const PlaylistArtist& artist) { return artist.id == artistId; });
    if (found != artists.cend())
        openArtist(depth, at(fromDepth).open().context().sourceId, found->id, found->name);
}

void PlaylistScreens::openSimilar(int fromDepth, const QString& artistId, int depth)
{
    if (!canOpen(fromDepth) || !canOpen(depth) || depth <= fromDepth)
        return;
    const OpenArtist& artist = artistAt(fromDepth).open();
    const auto& similar = artist.details().similar;
    const auto found = std::find_if(similar.cbegin(), similar.cend(),
        [&](const SimilarArtist& item) { return item.id == artistId; });
    if (found != similar.cend())
        openArtist(depth, artist.sourceId(), found->id, found->name);
}

void PlaylistScreens::openFolder(int fromDepth, const QString& playlistId)
{
    if (!canOpen(fromDepth) || !canOpen(fromDepth + 1))
        return;
    const PlaylistContext& context = at(fromDepth).open().context();
    if (context.isHistory || context.sourceId.isEmpty())
        return;
    at(fromDepth + 1).openPlaylist(context.sourceId, playlistId);
}

void PlaylistScreens::close(int depth)
{
    if (!canOpen(depth))
        return;
    OpenArtist& artist = artistAt(depth).open();
    if (artist.artistId().isEmpty())
        at(depth).close();
    else
        artist.close();
}

} // namespace ViewModel
