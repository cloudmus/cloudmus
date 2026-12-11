#include "SearchScreen.h"

#include <algorithm>
#include <utility>

#include "Core.h"
#include "FileUrl.h"
#include "PlaylistScreens.h"

namespace ViewModel {

namespace {

template<typename T, typename Notify>
void publish(T& previous, T value, Notify notify)
{
    if (previous == value)
        return;
    previous = std::move(value);
    notify();
}

} // namespace

SearchScreen::SearchScreen(App::Core& core, QObject* parent)
    : QObject(parent)
    , core_(core)
    , sourceRows_({ "sourceId", "name", "iconUrl", "enabled" })
    , artistRows_({ "artistId", "name", "coverUrl", "sourceIconUrl" })
    , albumRows_({ "playlistId", "title", "subtitle", "coverUrl", "sourceIconUrl" })
{
    trackRows_.setTrackStates(&core.trackStates());
    trackRows_.setPreload(&core.preload());
    trackRows_.setCaching(&core.caching());
    trackRows_.setCovers(&core.coverArtCache());

    auto& search = core.search();
    connect(&search, &Search::stateChanged, this, &SearchScreen::announceState);
    connect(&search, &Search::sourcesChanged, this, &SearchScreen::rebuildSources);
    connect(&search, &Search::resultsChanged, this, &SearchScreen::rebuildResults);
    connect(&core.nowPlaying(), &NowPlaying::trackChanged, this, &SearchScreen::markCurrent);
    connect(&core.coverArtCache(), &Covers::CoverArtCache::pixmapReady, this, [this](const QString& url) {
        artistRows_.coverReady(url);
        albumRows_.coverReady(url);
    });
    artistRows_.setCovers("coverUrl", [this](const QString& url) { return coverFileUrl(core_.coverArtCache(), url); });
    albumRows_.setCovers("coverUrl", [this](const QString& url) { return coverFileUrl(core_.coverArtCache(), url); });

    rebuildSources();
    rebuildResults();
    announceState();
}

QString SearchScreen::query() const { return core_.search().query(); }
QString SearchScreen::state() const
{
    switch (core_.search().state()) {
    case Search::State::NoQuery: return QStringLiteral("noQuery");
    case Search::State::NoSources: return QStringLiteral("noSources");
    case Search::State::Searching: return QStringLiteral("searching");
    case Search::State::Results: return QStringLiteral("results");
    case Search::State::Empty: return QStringLiteral("empty");
    case Search::State::Failed: return QStringLiteral("failed");
    }
    Q_UNREACHABLE();
}

bool SearchScreen::searching() const { return core_.search().searching(); }
QStringList SearchScreen::failures() const { return core_.search().failures(); }
int SearchScreen::trackCount() const { return int(core_.search().tracks().size()); }
int SearchScreen::artistCount() const { return int(core_.search().artists().size()); }
int SearchScreen::albumCount() const { return int(core_.search().albums().size()); }

bool SearchScreen::showSources() const
{
    const auto& sources = core_.search().sources();
    return std::count_if(sources.cbegin(), sources.cend(), [](const Search::Source& source) {
        return source.enabled;
    }) > 1;
}

void SearchScreen::announceState()
{
    publish(publishedQuery_, query(), [this] { emit queryChanged(); });
    publish(publishedState_, state(), [this] { emit stateChanged(); });
    publish(publishedSearching_, searching(), [this] { emit searchingChanged(); });
    publish(publishedFailures_, failures(), [this] { emit failuresChanged(); });
}

void SearchScreen::setQuery(const QString& text) { core_.search().setQuery(text); }
void SearchScreen::submit() { core_.search().submit(); }
void SearchScreen::retry() { core_.search().retry(); }
void SearchScreen::setSourceEnabled(const QString& sourceId, bool enabled)
{
    core_.search().setSourceEnabled(sourceId, enabled);
}

void SearchScreen::openArtist(int row, int depth)
{
    const auto& artists = core_.search().artists();
    if (!playlists_ || row < 0 || row >= artists.size())
        return;
    const auto& item = artists[row];
    playlists_->openArtist(depth, item.sourceId, item.artist.id, item.artist.name);
}

void SearchScreen::openAlbum(int row, int depth)
{
    const auto& albums = core_.search().albums();
    if (!playlists_ || row < 0 || row >= albums.size())
        return;
    const auto& item = albums[row];
    playlists_->openAlbum(depth, item.sourceId, item.album);
}

void SearchScreen::playRow(int row) { core_.search().playTrack(row); }

void SearchScreen::rebuildSources()
{
    QList<QVariantHash> rows;
    for (const auto& source : core_.search().sources()) {
        rows.append({
            { QStringLiteral("sourceId"), source.id },
            { QStringLiteral("name"), source.name },
            { QStringLiteral("iconUrl"), fileUrl(source.iconPath) },
            { QStringLiteral("enabled"), source.enabled },
        });
    }
    sourceRows_.setRows(rows);
    const bool show = showSources();
    trackRows_.setShowSources(show ? &core_.sources() : nullptr);
    rebuildArtistAndAlbumRows();
    publish(publishedShowSources_, show, [this] { emit showSourcesChanged(); });
}

void SearchScreen::rebuildArtistAndAlbumRows()
{
    const bool show = showSources();
    const auto sourceIconUrl = [this, show](const QString& sourceId) {
        return show ? fileUrl(core_.sources().iconPath(sourceId)) : QString();
    };
    QList<QVariantHash> artists;
    for (const auto& item : core_.search().artists()) {
        artists.append({
            { QStringLiteral("artistId"), item.artist.id },
            { QStringLiteral("name"), item.artist.name },
            { QStringLiteral("sourceIconUrl"), sourceIconUrl(item.sourceId) },
            { QStringLiteral("coverUrl"), item.artist.coverUrl.value_or(QString()) },
        });
    }
    artistRows_.setRows(artists);

    QList<QVariantHash> albums;
    for (const auto& item : core_.search().albums()) {
        albums.append({
            { QStringLiteral("playlistId"), item.album.id },
            { QStringLiteral("title"), item.album.title },
            { QStringLiteral("subtitle"), albumSubtitle(item.album) },
            { QStringLiteral("sourceIconUrl"), sourceIconUrl(item.sourceId) },
            { QStringLiteral("coverUrl"), item.album.coverUrl.value_or(QString()) },
        });
    }
    albumRows_.setRows(albums);
}

void SearchScreen::rebuildResults()
{
    rebuildArtistAndAlbumRows();
    QList<TrackListModel::MixedSourceEntry> tracks;
    tracks.reserve(core_.search().tracks().size());
    for (const auto& item : core_.search().tracks())
        tracks.append({ item.sourceId, item.track, QDateTime() });
    trackRows_.updateMixedSourceTracks(tracks);
    markCurrent();
    publish(publishedTrackCount_, trackCount(), [this] { emit trackCountChanged(); });
    publish(publishedArtistCount_, artistCount(), [this] { emit artistCountChanged(); });
    publish(publishedAlbumCount_, albumCount(), [this] { emit albumCountChanged(); });
}

void SearchScreen::markCurrent()
{
    const auto& now = core_.nowPlaying();
    trackRows_.setCurrentTrack(now.sourceId(), now.hasTrack() ? now.track().id : QString());
}

} // namespace ViewModel
