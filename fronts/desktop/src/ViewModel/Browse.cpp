#include "Browse.h"

#include "ActivePlaylist.h"
#include "Settings.h"
#include "Sources.h"

namespace ViewModel {

Browse::Browse(Rpc::SourceManager& sourceManager, Library::TrackStates& trackStates,
    Covers::CoverArtCache& coverArtCache, History::PlaybackHistory& history, Config::Settings& settings,
    Sources& sources, ActivePlaylist& activePlaylist, App::PlaylistEditing& playlistEditing, Messages& messages,
    const App::PlaylistTrackCache& playlistTracks, QObject* parent)
    : QObject(parent)
    , settings_(settings)
    , activePlaylist_(activePlaylist)
    , open_(sourceManager, trackStates, coverArtCache, history, activePlaylist, playlistEditing, messages,
          playlistTracks)
    , artist_(sourceManager, coverArtCache, open_)
{
    connect(&open_, &OpenPlaylist::rowsChanged, this, &Browse::rowsChanged);
    connect(&open_, &OpenPlaylist::headerChanged, this, &Browse::headerChanged);
    connect(&open_, &OpenPlaylist::loadingChanged, this, &Browse::loadingChanged);
    // Playing something from here (or the sidebar) brings the main area
    // back to front.
    connect(&activePlaylist_, &ActivePlaylist::activated, this, &Browse::close);
    connect(&activePlaylist_, &ActivePlaylist::contextChanged, this, &Browse::remember);
    connect(&sources, &Sources::sourceRemoved, this, [this](const QString& sourceId) {
        backStack_.removeIf([&](const PreviousPage& page) { return page.sourceId == sourceId; });
        if ((page_ == Page::Source && sourceId_ == sourceId)
            || (page_ == Page::Artist && artist_.sourceId() == sourceId)
            || (page_ == Page::Playlist && open_.context().sourceId == sourceId))
            back();
    });

    // The last run's page comes back once its source has listed its
    // playlists — History at once. (The active playlist restores itself
    // first, see ActivePlaylist, which is created before this.)
    pending_ = settings_.sidebarSelection();
    connect(&sources, &Sources::playlistsLoaded, this, &Browse::restoreFrom);
    if (pending_ == QStringLiteral("history")) {
        pending_.clear();
        if (!activePlaylist_.context().isHistory)
            openHistory();
    }
}

void Browse::openPlaylist(const QString& sourceId, const Playlist& playlist)
{
    pending_.clear();
    backStack_.clear();
    showPlaylist(PlaylistContext { sourceId, playlist });
}

void Browse::showPlaylist(const PlaylistContext& context)
{
    // The active playlist is what the main area already shows.
    if (activePlaylist_.context().sameAs(context)) {
        close();
        return;
    }
    if (page_ == Page::Artist)
        artist_.close();
    open_.setContext(context);
    setPage(Page::Playlist, QString());
    if (context.isHistory)
        open_.fillHistory();
    else
        open_.load();
}

void Browse::openHistory()
{
    pending_.clear();
    backStack_.clear();
    showPlaylist(activePlaylist_.historyContext());
}

void Browse::openSource(const QString& sourceId)
{
    pending_.clear();
    backStack_.clear();
    if (page_ == Page::Artist)
        artist_.close();
    open_.setContext(PlaylistContext());
    setPage(Page::Source, sourceId);
    open_.announceRows();
}

void Browse::pushPage()
{
    if (page_ == Page::None)
        return;
    const QString sourceId = page_ == Page::Artist ? artist_.sourceId()
        : page_ == Page::Source                    ? sourceId_
                                                   : open_.context().sourceId;
    backStack_.append(PreviousPage { page_, sourceId, open_.context(), artist_.details(), artist_.hasDetails() });
}

void Browse::openArtist(const QString& sourceId, const QString& artistId, const QString& name)
{
    if (sourceId.isEmpty() || artistId.isEmpty())
        return;
    pending_.clear();
    pushPage();
    page_ = Page::Artist;
    sourceId_ = sourceId;
    artist_.open(sourceId, artistId, name);
    emit pageChanged();
}

void Browse::openAlbum(const QString& sourceId, const Playlist& album)
{
    if (sourceId.isEmpty() || album.id.isEmpty())
        return;
    pending_.clear();
    pushPage();
    showPlaylist(PlaylistContext { sourceId, album });
}

void Browse::back()
{
    if (backStack_.isEmpty()) {
        close();
        return;
    }
    const PreviousPage previous = backStack_.takeLast();
    switch (previous.page) {
    case Page::Artist:
        page_ = Page::Artist;
        sourceId_ = previous.sourceId;
        if (previous.hasArtistDetails)
            artist_.restore(previous.sourceId, previous.artist);
        else
            artist_.open(previous.sourceId, previous.artist.id, previous.artist.name);
        emit pageChanged();
        break;
    case Page::Playlist:
        showPlaylist(previous.context);
        break;
    case Page::Source:
        if (page_ == Page::Artist)
            artist_.close();
        open_.setContext(PlaylistContext());
        setPage(Page::Source, previous.sourceId);
        open_.announceRows();
        break;
    case Page::None:
        close();
        break;
    }
}

void Browse::close()
{
    pending_.clear();
    backStack_.clear();
    if (page_ == Page::None)
        return;
    if (page_ == Page::Artist)
        artist_.close();
    open_.setContext(PlaylistContext());
    setPage(Page::None, QString());
    open_.announceRows();
}

void Browse::playRow(int row)
{
    if (page_ == Page::Playlist || page_ == Page::Artist)
        open_.playRow(row);
}

void Browse::playAll()
{
    if (page_ == Page::Playlist || page_ == Page::Artist)
        open_.playAll();
}

QString Browse::selectionKey() const
{
    if (page_ == Page::Artist)
        return {};
    if (page_ == Page::Source)
        return QStringLiteral("source:") + sourceId_;
    const PlaylistContext& context = page_ == Page::Playlist ? open_.context() : activePlaylist_.context();
    if (!context.isValid())
        return QString();
    if (context.isHistory)
        return QStringLiteral("history");
    if (!playlistIsListed(context.playlist))
        return {};
    return QStringLiteral("playlist:%1:%2").arg(context.sourceId, context.playlist.id);
}

void Browse::setPage(Page page, const QString& sourceId)
{
    page_ = page;
    sourceId_ = sourceId;
    emit pageChanged();
    remember();
}

void Browse::remember()
{
    // Not while the last run's is still waiting for its source to load:
    // what's selected until then (nothing, or the restored active
    // playlist) isn't the user's choice.
    const auto& context = page_ == Page::Playlist ? open_.context() : activePlaylist_.context();
    if (pending_.isEmpty() && page_ != Page::Artist
        && (page_ == Page::Source || playlistIsListed(context.playlist)))
        settings_.setSidebarSelection(selectionKey());
}

void Browse::restoreFrom(const QString& sourceId, const QList<Playlist>& playlists)
{
    if (pending_.isEmpty())
        return;
    const QString key = pending_;
    if (key == QStringLiteral("source:") + sourceId) {
        openSource(sourceId);
        return;
    }
    const QString prefix = QStringLiteral("playlist:%1:").arg(sourceId);
    if (!key.startsWith(prefix))
        return;
    pending_.clear();
    const QString playlistId = key.mid(prefix.size());
    for (const Playlist& playlist : playlists) {
        if (playlist.id != playlistId || !playlistIsListed(playlist))
            continue;
        // The active playlist is already in the main area — selecting it
        // is all there is to do.
        if (!activePlaylist_.context().sameAs(PlaylistContext { sourceId, playlist }))
            openPlaylist(sourceId, playlist);
        break;
    }
}

} // namespace ViewModel
