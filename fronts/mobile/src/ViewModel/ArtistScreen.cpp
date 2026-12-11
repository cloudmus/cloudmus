#include "ArtistScreen.h"

#include <QUrl>

#include "Core.h"
#include "ImageCaption.h"
#include "PlaylistScreen.h"

namespace ViewModel {

ArtistScreen::ArtistScreen(App::Core& core, PlaylistScreen& playlist, QObject* parent)
    : QObject(parent)
    , core_(core)
    , largeCover_(core.coverArtCache())
    , playlist_(playlist)
    , open_(core.sourceManager(), core.coverArtCache(), playlist.open())
    , albums_({ "playlistId", "title", "subtitle", "coverUrl" })
    , similar_({ "artistId", "name", "coverUrl" })
    , links_({ "title", "url", "kind" })
{
    connect(&open_, &OpenArtist::changed, this, [this] {
        if (sourceId_ != open_.sourceId() || artistId_ != open_.artistId()) {
            sourceId_ = open_.sourceId();
            artistId_ = open_.artistId();
            setFilter({});
        } else {
            rebuildRows();
        }
        const auto& details = open_.details();
        if (largeCover_.update(sourceId_, artistId_, details.largeCoverUrl.value_or(QString()),
                details.coverUrl.value_or(QString())))
            emit largeCoverUrlChanged();
        emit canSaveChanged();
        emit isSavedChanged();
        QList<QVariantHash> rows;
        for (const ArtistLink& link : open_.details().links)
            rows.append({ { QStringLiteral("title"), link.title }, { QStringLiteral("url"), link.url },
                { QStringLiteral("kind"), link.kind } });
        links_.setRows(rows);
        emit nameChanged();
        emit captionLinesChanged();
        emit descriptionChanged();
        emit factsChanged();
        emit webUrlChanged();
        emit loadingChanged();
        emit failedChanged();
        emit errorTextChanged();
        emit linkCountChanged();
    });
    const auto resolve = [this](const QString& url) { return localCoverUrl(url); };
    albums_.setCovers("coverUrl", resolve);
    similar_.setCovers("coverUrl", resolve);
    connect(&core.coverArtCache(), &Covers::CoverArtCache::pixmapReady, this, [this](const QString& url) {
        if (largeCover_.ready(url))
            emit largeCoverUrlChanged();
        albums_.coverReady(url);
        similar_.coverReady(url);
        if (open_.details().coverUrl == url)
            emit coverUrlChanged();
    });
    connect(&core.savedItems(), &Library::SavedItems::changed, this, [this](const QString& sourceId) {
        if (open_.sourceId() == sourceId)
            emit isSavedChanged();
    });
    connect(&playlist_.rows(), &QAbstractItemModel::modelReset, this, &ArtistScreen::trackCountChanged);
    connect(&playlist_.rows(), &QAbstractItemModel::rowsInserted, this, &ArtistScreen::trackCountChanged);
    connect(&playlist_.rows(), &QAbstractItemModel::rowsRemoved, this, &ArtistScreen::trackCountChanged);
    connect(&core.sources(), &Sources::sourceRemoved, this, [this](const QString& sourceId) {
        if (open_.sourceId() == sourceId)
            open_.close();
    });
}

QString ArtistScreen::localCoverUrl(const QString& url) const
{
    if (url.isEmpty())
        return { };
    const QString file = core_.coverArtCache().localFile(url);
    return file.isEmpty() ? QString() : QUrl::fromLocalFile(file).toString();
}

QVariantList ArtistScreen::captionLines() const
{
    Covers::ImageCaption caption;
    caption.kind = Covers::ImageCaption::Kind::Artist;
    caption.title = name();
    return caption.linesVariant();
}

QString ArtistScreen::coverUrl() const { return localCoverUrl(open_.details().coverUrl.value_or(QString())); }

int ArtistScreen::trackCount() const { return playlist_.rows().rowCount(); }

void ArtistScreen::setFilter(const QString& text)
{
    filter_ = text.trimmed();
    playlist_.setFilter(filter_);
    rebuildRows();
}

bool ArtistScreen::canSave() const
{
    return !open_.artistId().isEmpty()
        && core_.savedItems().canSave(open_.sourceId(), Library::SavedItems::Kind::Artist);
}

bool ArtistScreen::isSaved() const
{
    return core_.savedItems().isSaved(open_.sourceId(), Library::SavedItems::Kind::Artist, open_.artistId());
}

void ArtistScreen::toggleSaved()
{
    if (!canSave())
        return;
    const auto& artist = open_.details();
    core_.savedItems().setSaved(open_.sourceId(), SavedArtist { artist.id, artist.name, artist.coverUrl }, !isSaved());
}

void ArtistScreen::requestLargeCover()
{
    if (largeCover_.request())
        emit largeCoverUrlChanged();
}

void ArtistScreen::rebuildRows()
{
    QList<QVariantHash> albums;
    for (const Playlist& album : open_.filteredAlbums(filter_)) {
        albums.append({ { QStringLiteral("playlistId"), album.id }, { QStringLiteral("title"), album.title },
            { QStringLiteral("subtitle"), album.year ? QString::number(*album.year) : QString() },
            { QStringLiteral("coverUrl"), album.coverUrl.value_or(QString()) } });
    }
    albums_.setRows(albums);
    QList<QVariantHash> similar;
    for (const SimilarArtist& artist : open_.filteredSimilar(filter_)) {
        similar.append({ { QStringLiteral("artistId"), artist.id }, { QStringLiteral("name"), artist.name },
            { QStringLiteral("coverUrl"), artist.coverUrl.value_or(QString()) } });
    }
    similar_.setRows(similar);
    emit albumCountChanged();
    emit similarCountChanged();
    emit coverUrlChanged();
}

} // namespace ViewModel
