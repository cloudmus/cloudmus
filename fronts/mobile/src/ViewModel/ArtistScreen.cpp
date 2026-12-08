#include "ArtistScreen.h"

#include <QUrl>

#include <algorithm>

#include "Core.h"
#include "PlaylistScreen.h"

namespace ViewModel {

ArtistScreen::ArtistScreen(App::Core& core, PlaylistScreen& playlist, QObject* parent)
    : QObject(parent)
    , core_(core)
    , open_(core.sourceManager(), core.coverArtCache(), playlist.open())
    , albums_({ "playlistId", "title", "subtitle", "coverUrl" })
    , similar_({ "artistId", "name", "coverUrl" })
    , links_({ "title", "url", "kind" })
{
    connect(&open_, &OpenArtist::changed, this, [this] {
        rebuildCovers();
        QList<QVariantHash> rows;
        for (const ArtistLink& link : open_.details().links)
            rows.append({ { QStringLiteral("title"), link.title }, { QStringLiteral("url"), link.url },
                { QStringLiteral("kind"), link.kind } });
        links_.setRows(rows);
        emit nameChanged();
        emit descriptionChanged();
        emit factsChanged();
        emit webUrlChanged();
        emit loadingChanged();
        emit failedChanged();
        emit errorTextChanged();
        emit albumCountChanged();
        emit similarCountChanged();
        emit linkCountChanged();
    });
    connect(&core.coverArtCache(), &Covers::CoverArtCache::pixmapReady, this, [this](const QString& url) {
        const ArtistDetails& details = open_.details();
        if (std::any_of(details.albums.cbegin(), details.albums.cend(),
                       [&](const Playlist& album) { return album.coverUrl == url; })
            || std::any_of(details.similar.cbegin(), details.similar.cend(),
                [&](const SimilarArtist& artist) { return artist.coverUrl == url; })) {
            rebuildCovers();
        } else if (details.coverUrl == url) {
            emit coverUrlChanged();
        }
    });
    connect(&core.sources(), &Sources::sourceRemoved, this, [this](const QString& sourceId) {
        if (open_.sourceId() == sourceId)
            open_.close();
    });
}

QString ArtistScreen::localCoverUrl(const QString& url) const
{
    const QString file = core_.coverArtCache().localFile(url);
    return file.isEmpty() ? QString() : QUrl::fromLocalFile(file).toString();
}

QString ArtistScreen::coverUrl() const { return localCoverUrl(open_.details().coverUrl.value_or(QString())); }

void ArtistScreen::rebuildCovers()
{
    QList<QVariantHash> albums;
    for (const Playlist& album : open_.details().albums) {
        albums.append({ { QStringLiteral("playlistId"), album.id }, { QStringLiteral("title"), album.title },
            { QStringLiteral("subtitle"), album.year ? QString::number(*album.year) : QString() },
            { QStringLiteral("coverUrl"), localCoverUrl(album.coverUrl.value_or(QString())) } });
    }
    albums_.setRows(albums);
    QList<QVariantHash> similar;
    for (const SimilarArtist& artist : open_.details().similar) {
        similar.append({ { QStringLiteral("artistId"), artist.id }, { QStringLiteral("name"), artist.name },
            { QStringLiteral("coverUrl"), localCoverUrl(artist.coverUrl.value_or(QString())) } });
    }
    similar_.setRows(similar);
    emit coverUrlChanged();
}

} // namespace ViewModel
