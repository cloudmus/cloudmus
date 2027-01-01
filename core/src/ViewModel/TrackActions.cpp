#include "TrackActions.h"

#include <QJsonObject>

#include "ActivePlaylist.h"
#include "Downloads.h"
#include "PlaylistEditing.h"
#include "RpcClient.h"
#include "SourceManager.h"

namespace ViewModel {

TrackActions::TrackActions(Rpc::SourceManager& sourceManager, ActivePlaylist& activePlaylist,
    Downloads& downloads, App::PlaylistEditing& playlistEditing, QObject* parent)
    : QObject(parent)
    , sourceManager_(sourceManager)
    , activePlaylist_(activePlaylist)
    , downloads_(downloads)
    , playlistEditing_(playlistEditing)
{
}

TrackActions::Available TrackActions::available(const QString& sourceId) const
{
    const Rpc::RpcClient* client = sourceManager_.client(sourceId);
    const QJsonObject capabilities = client != nullptr ? client->capabilities() : QJsonObject();
    const QJsonObject feedback = capabilities.value(QStringLiteral("feedback")).toObject();
    Available result;
    result.like = feedback.value(QStringLiteral("like")).toBool();
    result.dislike = feedback.value(QStringLiteral("dislike")).toBool();
    result.radio = capabilities.value(QStringLiteral("browse")).toObject().value(QStringLiteral("radio")).toBool();
    // Only while downloads are on (Settings → Downloads).
    result.download = downloads_.isEnabled() && Downloads::canSave(capabilities);
    result.playlists = playlistEditing_.canEdit(sourceId);
    return result;
}

bool TrackActions::supportsBrowse(const QString& sourceId, const QString& capability) const
{
    const Rpc::RpcClient* client = sourceManager_.client(sourceId);
    return client && client->capabilities().value(QStringLiteral("browse")).toObject().value(capability).toBool();
}

QList<Artist> TrackActions::artists(const QString& sourceId, const Track& track) const
{
    if (!supportsBrowse(sourceId, QStringLiteral("artists")))
        return {};
    QList<Artist> artists = track.artists;
    artists.removeIf([](const Artist& artist) { return artist.id.isEmpty(); });
    return artists;
}

QList<PlaylistArtist> TrackActions::artists(const QString& sourceId, const Playlist& playlist) const
{
    if (!supportsBrowse(sourceId, QStringLiteral("artists")) || !playlist.artists)
        return {};
    auto artists = *playlist.artists;
    artists.removeIf([](const PlaylistArtist& artist) { return artist.id.isEmpty(); });
    return artists;
}

std::optional<Playlist> TrackActions::album(const QString& sourceId, const Track& track) const
{
    if (!track.album || track.album->id.isEmpty() || !supportsBrowse(sourceId, QStringLiteral("albums")))
        return std::nullopt;
    Playlist album {};
    album.id = track.album->id;
    album.title = track.album->title;
    album.coverUrl = track.album->coverUrl;
    album.kind = QStringLiteral("album");
    album.coverIcon = QStringLiteral("album");
    QList<PlaylistArtist> artists;
    for (const Artist& artist : track.artists)
        artists.append(PlaylistArtist { artist.id, artist.name });
    album.artists = artists;
    return album;
}

bool TrackActions::canDownloadPlaylist(const QString& sourceId, const Playlist& playlist) const
{
    if (!downloads_.isEnabled() || sourceId.isEmpty() || !playlistHasSource(playlist)
        || playlist.kind == QStringLiteral("radioStation"))
        return false;
    const Rpc::RpcClient* client = sourceManager_.client(sourceId);
    return client != nullptr && Downloads::canSave(client->capabilities());
}

void TrackActions::playNow(const QString& sourceId, const Track& track) { activePlaylist_.playNow(sourceId, track); }

void TrackActions::playNext(const QString& sourceId, const Track& track) { activePlaylist_.playNext(sourceId, track); }

void TrackActions::addToQueue(const QString& sourceId, const Track& track) { activePlaylist_.addToQueue(sourceId, track); }

void TrackActions::startRadio(const QString& sourceId, const Track& track, const QString& title)
{
    // The bare track id — each backend that declares browse.radio decides
    // for itself how to turn a track id into whatever station-addressing
    // scheme it needs (e.g. Yandex's rotor API wants a "track:<id>"-style
    // address; YouTube's get_watch_playlist takes a plain videoId directly).
    // A front-imposed prefix here broke YouTube radio (it received
    // "track:<id>" as a literal, invalid videoId) — seed is source-defined
    // per docs/protocol.md §7.1, so the front must not format it.
    const PlaylistContext context { sourceId,
        Playlist { track.id, title, std::nullopt, std::nullopt, 0, QStringLiteral("radioStation") } };
    activePlaylist_.startRadio(sourceId, track.id, context, track).detach();
}

} // namespace ViewModel
