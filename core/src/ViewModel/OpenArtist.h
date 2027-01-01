#pragma once

#include <QObject>

#include "Coro.h"
#include "Models.h"

namespace Covers {
class CoverArtCache;
}
namespace Rpc {
class SourceManager;
}

namespace ViewModel {

class OpenPlaylist;

class OpenArtist : public QObject {
    Q_OBJECT

public:
    OpenArtist(Rpc::SourceManager& sources, Covers::CoverArtCache& covers, OpenPlaylist& popular,
        QObject* parent = nullptr);

    const QString& sourceId() const { return sourceId_; }
    const QString& artistId() const { return artistId_; }
    const ArtistDetails& details() const { return details_; }
    QString facts() const;
    static QString factsFor(const ArtistDetails& details);
    static bool isWebLink(const QString& link);
    // Those of a source's links that may be opened.
    static QList<ArtistLink> webLinks(QList<ArtistLink> links);
    // What a filter's (trimmed) text finds.
    static bool matches(const Playlist& album, const QString& needle);
    static bool matches(const SimilarArtist& artist, const QString& needle);
    QList<Playlist> filteredAlbums(const QString& filter) const;
    QList<SimilarArtist> filteredSimilar(const QString& filter) const;
    bool loading() const { return loading_; }
    const QString& error() const { return error_; }
    bool hasDetails() const { return hasDetails_; }

    void open(const QString& sourceId, const QString& artistId, const QString& name);
    void restore(const QString& sourceId, const ArtistDetails& details);
    void retry();
    void refresh();
    void close();

signals:
    void changed();

private:
    Rpc::Task<void> fetch(QString sourceId, QString artistId, quint64 revision);
    void apply(ArtistDetails details);

    Rpc::SourceManager& sources_;
    Covers::CoverArtCache& covers_;
    OpenPlaylist& popular_;
    QString sourceId_;
    QString artistId_;
    ArtistDetails details_ {};
    QString error_;
    quint64 revision_ = 0;
    bool loading_ = false;
    bool hasDetails_ = false;
};

} // namespace ViewModel
