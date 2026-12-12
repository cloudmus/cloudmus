#include "Browse.h"

#include <algorithm>

#include "ActivePlaylist.h"
#include "Settings.h"
#include "SavedItems.h"
#include "Sources.h"

namespace ViewModel {

BrowseEntry::BrowseEntry(Browse& browse, quint64 id, BrowsePage page, QString sourceId)
    : QObject(&browse)
    , id_(id)
    , page_(page)
    , sourceId_(std::move(sourceId))
    , open_(browse.sourceManager_, browse.trackStates_, browse.coverArtCache_, browse.history_,
          browse.activePlaylist_, browse.playlistEditing_, browse.messages_, browse.playlistTracks_)
    , artist_(browse.sourceManager_, browse.coverArtCache_, open_)
{
    connect(&open_, &OpenPlaylist::rowsChanged, this, &BrowseEntry::rowsChanged);
    connect(&open_, &OpenPlaylist::headerChanged, this, &BrowseEntry::headerChanged);
    connect(&open_, &OpenPlaylist::loadingChanged, this, &BrowseEntry::loadingChanged);
    connect(&artist_, &OpenArtist::changed, this, &BrowseEntry::artistChanged);
}

Browse::Browse(Rpc::SourceManager& sourceManager, Library::TrackStates& trackStates,
    Covers::CoverArtCache& coverArtCache, History::PlaybackHistory& history, Config::Settings& settings,
    Sources& sources, ActivePlaylist& activePlaylist, App::PlaylistEditing& playlistEditing, Messages& messages,
    const App::PlaylistTrackCache& playlistTracks, QObject* parent)
    : QObject(parent)
    , sourceManager_(sourceManager)
    , trackStates_(trackStates)
    , coverArtCache_(coverArtCache)
    , history_(history)
    , settings_(settings)
    , activePlaylist_(activePlaylist)
    , sources_(sources)
    , playlistEditing_(playlistEditing)
    , messages_(messages)
    , playlistTracks_(playlistTracks)
    , empty_(new Entry(*this, 0, Page::None, {}))
{
    connect(&activePlaylist_, &ActivePlaylist::activated, this, &Browse::close);
    connect(&activePlaylist_, &ActivePlaylist::contextChanged, this, &Browse::remember);
    connect(&sources, &Sources::sourceRemoved, this, [this](const QString& sourceId) {
        Entry* previous = current();
        for (qsizetype index = stack_.size(); index-- > 0;) {
            if (stack_.at(index)->sourceId() == sourceId)
                removeAt(index);
        }
        if (current() != previous)
            announceCurrent();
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
    } else if (pending_ == QStringLiteral("search")) {
        openSearch();
    }
}

Browse::Entry* Browse::makeEntry(Page page, const QString& sourceId)
{
    auto* entry = new Entry(*this, nextId_++, page, sourceId);
    connect(entry, &Entry::rowsChanged, this, [this, entry] {
        if (current() == entry)
            emit rowsChanged();
    });
    connect(entry, &Entry::headerChanged, this, [this, entry] {
        if (current() == entry)
            emit headerChanged();
    });
    connect(entry, &Entry::artistChanged, this, [this, entry] {
        if (current() == entry)
            emit artistChanged();
    });
    connect(entry, &Entry::loadingChanged, this, [this, entry](bool loading) {
        if (current() == entry)
            emit loadingChanged(loading);
    });
    return entry;
}

void Browse::push(Entry* entry)
{
    stack_.append(entry);
    emit pushed(entry);
    announceCurrent();
}

void Browse::removeAt(qsizetype index)
{
    Entry* entry = stack_.takeAt(index);
    emit popped(entry);
    entry->deleteLater();
}

void Browse::announceCurrent()
{
    emit pageChanged();
    emit rowsChanged();
    emit loadingChanged(isLoading());
    remember();
}

void Browse::openPlaylist(const QString& sourceId, const Playlist& playlist)
{
    const PlaylistContext context { sourceId, playlist };
    close();
    showPlaylist(context);
}

void Browse::showPlaylist(const PlaylistContext& context)
{
    if (activePlaylist_.context().sameAs(context)) {
        close();
        return;
    }
    pushPlaylist(context);
}

void Browse::pushPlaylist(const PlaylistContext& context)
{
    auto* entry = makeEntry(Page::Playlist, context.sourceId);
    entry->open_.setContext(context);
    push(entry);
    if (current() != entry)
        return;
    if (context.isHistory)
        entry->open_.fillHistory();
    else
        entry->open_.load();
}

void Browse::openHistory()
{
    close();
    showPlaylist(activePlaylist_.historyContext());
}

void Browse::openSource(const QString& sourceId)
{
    const QString id = sourceId;
    close();
    push(makeEntry(Page::Source, id));
}

bool Browse::hasSearchPage() const
{
    return std::any_of(stack_.cbegin(), stack_.cend(), [](const Entry* entry) {
        return entry->page() == Page::Search;
    });
}

void Browse::openSearch(bool keepCurrent)
{
    if (page() == Page::Search)
        return;
    if (hasSearchPage()) {
        while (page() != Page::Search)
            removeAt(stack_.size() - 1);
        announceCurrent();
    } else {
        if (!keepCurrent)
            close();
        push(makeEntry(Page::Search, {}));
    }
}

void Browse::openArtist(const QString& sourceId, const QString& artistId, const QString& name)
{
    if (sourceId.isEmpty() || artistId.isEmpty())
        return;
    if (page() == Page::Artist && this->sourceId() == sourceId && artist().artistId() == artistId)
        return;
    pending_.clear();
    auto* entry = makeEntry(Page::Artist, sourceId);
    entry->artist_.open(sourceId, artistId, name);
    push(entry);
}

void Browse::openSavedArtist(const QString& sourceId, const QString& artistId, const QString& name)
{
    close();
    openArtist(sourceId, artistId, name);
}

void Browse::openSavedAlbum(const QString& sourceId, const Playlist& album)
{
    openPlaylist(sourceId, album);
}

void Browse::openAlbum(const QString& sourceId, const Playlist& album)
{
    if (sourceId.isEmpty() || album.id.isEmpty())
        return;
    pending_.clear();
    const PlaylistContext target { sourceId, album };
    if (page() == Page::Playlist && context().sameAs(target))
        return;
    // Asked for by name, so it opens even while it's the one playing: the main
    // area shows the queue, not the album.
    pushPlaylist(target);
}

void Browse::back()
{
    pending_.clear();
    if (stack_.isEmpty())
        return;
    removeAt(stack_.size() - 1);
    announceCurrent();
}

void Browse::close()
{
    pending_.clear();
    if (stack_.isEmpty())
        return;
    while (!stack_.isEmpty())
        removeAt(stack_.size() - 1);
    announceCurrent();
}

void Browse::dropTracks(const QString& sourceId, const QStringList& trackIds)
{
    const auto entries = stack_;
    for (Entry* entry : entries)
        entry->open_.dropTracks(sourceId, trackIds);
}

void Browse::playRow(int row)
{
    if (current())
        current()->playRow(row);
}

void Browse::playAll()
{
    if (current())
        current()->playAll();
}

QString Browse::selectionKey() const
{
    // Only while it's what's on screen: a playlist or album opened from the
    // search results is what the next run should come back to, not search.
    if (page() == Page::Search)
        return QStringLiteral("search");
    const auto* saved = sources_.savedItems();
    if (page() == Page::Artist) {
        const auto& id = artist().artistId();
        return saved && saved->isSaved(sourceId(), Library::SavedItems::Kind::Artist, id)
            ? QStringLiteral("artist:%1:%2").arg(sourceId(), id) : QString();
    }
    if (page() == Page::Source)
        return QStringLiteral("source:") + sourceId();
    const PlaylistContext& context = page() == Page::Playlist ? this->context() : activePlaylist_.context();
    if (!context.isValid())
        return QString();
    if (context.isHistory)
        return QStringLiteral("history");
    if (context.playlist.kind == QStringLiteral("album") && saved
        && saved->isSaved(context.sourceId, Library::SavedItems::Kind::Album, context.playlist.id))
        return QStringLiteral("album:%1:%2").arg(context.sourceId, context.playlist.id);
    if (!playlistIsListed(context.playlist))
        return {};
    return QStringLiteral("playlist:%1:%2").arg(context.sourceId, context.playlist.id);
}

void Browse::remember()
{
    // Not while the last run's is still waiting for its source to load:
    // what's selected until then (nothing, or the restored active
    // playlist) isn't the user's choice.
    const auto& context = page() == Page::Playlist ? this->context() : activePlaylist_.context();
    if (!pending_.isEmpty())
        return;
    if (page() == Page::Search || (page() != Page::Artist && (page() == Page::Source
        || playlistIsListed(context.playlist) || !playlistHasSource(context.playlist))))
        settings_.setSidebarSelection(selectionKey());
    else if (settings_.sidebarSelection() == QStringLiteral("search"))
        settings_.setSidebarSelection(QString()); // left the search page for one that isn't remembered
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
