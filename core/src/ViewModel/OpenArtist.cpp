#include "OpenArtist.h"

#include <QPointer>
#include <QStringList>
#include <QUrl>

#include "CoverArtCache.h"
#include "OpenPlaylist.h"
#include "RpcClient.h"
#include "RpcMethods.h"
#include "SourceManager.h"
#include "TrackFilterModel.h"

namespace ViewModel {

bool OpenArtist::isWebLink(const QString& link)
{
    const QUrl url(link, QUrl::StrictMode);
    return url.isValid() && !url.host().isEmpty()
        && (url.scheme() == QStringLiteral("https") || url.scheme() == QStringLiteral("http"));
}

QList<ArtistLink> OpenArtist::webLinks(QList<ArtistLink> links)
{
    links.removeIf([](const ArtistLink& link) { return !isWebLink(link.url); });
    return links;
}

OpenArtist::OpenArtist(Rpc::SourceManager& sources, Covers::CoverArtCache& covers, OpenPlaylist& popular,
    QObject* parent)
    : QObject(parent)
    , sources_(sources)
    , covers_(covers)
    , popular_(popular)
{
}

QString OpenArtist::facts() const { return factsFor(details_); }

QString OpenArtist::factsFor(const ArtistDetails& details)
{
    QStringList facts {
        details.genres.value_or(QStringList()).join(QStringLiteral(", ")),
        details.countries.value_or(QStringList()).join(QStringLiteral(", ")),
        details.listeners ? tr("%1 listeners").arg(*details.listeners) : QString()
    };
    facts.removeAll(QString());
    return facts.join(QStringLiteral(" · "));
}

bool OpenArtist::matches(const Playlist& album, const QString& needle)
{
    return matchesFilter(album.title, needle) || (album.year && matchesFilter(QString::number(*album.year), needle));
}

bool OpenArtist::matches(const SimilarArtist& artist, const QString& needle)
{
    return matchesFilter(artist.name, needle);
}

QList<Playlist> OpenArtist::filteredAlbums(const QString& filter) const
{
    const QString needle = filter.trimmed();
    auto albums = details_.albums;
    albums.removeIf([&](const Playlist& album) { return !matches(album, needle); });
    return albums;
}

QList<SimilarArtist> OpenArtist::filteredSimilar(const QString& filter) const
{
    const QString needle = filter.trimmed();
    auto similar = details_.similar;
    similar.removeIf([&](const SimilarArtist& artist) { return !matches(artist, needle); });
    return similar;
}

void OpenArtist::open(const QString& sourceId, const QString& artistId, const QString& name)
{
    if (sourceId.isEmpty() || artistId.isEmpty())
        return;
    sourceId_ = sourceId;
    artistId_ = artistId;
    ArtistDetails hint {};
    hint.id = artistId;
    hint.name = name;
    details_ = std::move(hint);
    hasDetails_ = false;
    retry();
}

void OpenArtist::restore(const QString& sourceId, const ArtistDetails& details)
{
    ++revision_;
    sourceId_ = sourceId;
    artistId_ = details.id;
    apply(details);
}

void OpenArtist::retry()
{
    if (sourceId_.isEmpty() || artistId_.isEmpty())
        return;
    const quint64 revision = ++revision_;
    error_.clear();
    loading_ = true;
    popular_.close();
    emit changed();
    if (revision == revision_)
        fetch(sourceId_, artistId_, revision).detach();
}

void OpenArtist::refresh()
{
    if (sourceId_.isEmpty() || artistId_.isEmpty() || loading_)
        return;
    const quint64 revision = ++revision_;
    error_.clear();
    loading_ = true;
    emit changed();
    if (revision == revision_)
        fetch(sourceId_, artistId_, revision).detach();
}

void OpenArtist::close()
{
    ++revision_;
    sourceId_.clear();
    artistId_.clear();
    details_ = {};
    error_.clear();
    loading_ = false;
    hasDetails_ = false;
    popular_.close();
    emit changed();
}

Rpc::Task<void> OpenArtist::fetch(QString sourceId, QString artistId, quint64 revision)
{
    const QPointer<OpenArtist> self(this);
    ArtistDetails result;
    QString error;
    if (Rpc::RpcClient* client = sources_.client(sourceId)) {
        try {
            result = co_await Rpc::catalogGetArtist(*client, GetArtistParams { artistId });
        } catch (const std::exception& e) {
            error = QString::fromUtf8(e.what());
        }
    } else {
        error = tr("Source unavailable");
    }
    if (!self || revision != revision_)
        co_return;
    if (error.isEmpty()) {
        result.id = artistId;
        apply(std::move(result));
    } else {
        loading_ = false;
        error_ = error;
        emit changed();
    }
}

void OpenArtist::apply(ArtistDetails details)
{
    details.links = webLinks(std::move(details.links));
    if (details.webUrl && !isWebLink(*details.webUrl))
        details.webUrl.reset();
    covers_.assignSource(sourceId_, details.coverUrl.value_or(QString()));
    for (const Playlist& album : details.albums)
        covers_.assignSource(sourceId_, album.coverUrl.value_or(QString()));
    for (const SimilarArtist& artist : details.similar)
        covers_.assignSource(sourceId_, artist.coverUrl.value_or(QString()));
    details_ = std::move(details);
    loading_ = false;
    error_.clear();
    hasDetails_ = true;
    if (details_.popular)
        popular_.open(sourceId_, *details_.popular);
    else
        popular_.close();
    emit changed();
}

} // namespace ViewModel
