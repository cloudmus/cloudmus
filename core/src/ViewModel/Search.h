#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QTimer>

#include <optional>

#include "Coro.h"
#include "Debounce.h"
#include "Models.h"

namespace Config {
class Settings;
}
namespace Covers {
class CoverArtCache;
}
namespace Library {
class TrackStates;
}
namespace Rpc {
class AuthStates;
class RpcClient;
class SourceManager;
}

namespace ViewModel {

class ActivePlaylist;
class Sources;

class Search : public QObject {
    Q_OBJECT

public:
    struct Source {
        QString id;
        QString name;
        QString iconPath;
        bool enabled;
        bool operator==(const Source&) const = default;
    };
    struct ArtistRow { QString sourceId; SavedArtist artist; };
    struct AlbumRow { QString sourceId; Playlist album; };
    struct TrackRow { QString sourceId; Track track; };

    static void deduplicateResult(SearchResult& result);
    static void mergeResults(const QStringList& ids, const QList<SearchResult>& answers,
        QList<ArtistRow>& artists, QList<AlbumRow>& albums, QList<TrackRow>& tracks);

    enum class State { NoQuery, NoSources, Searching, Results, Empty, Failed };
    Q_ENUM(State)

    Search(Rpc::SourceManager& manager, Sources& sources, Rpc::AuthStates& auth, Config::Settings& settings,
        Library::TrackStates& trackStates, Covers::CoverArtCache& covers, ActivePlaylist& activePlaylist);

    const QString& query() const { return query_; }
    const QList<Source>& sources() const { return sources_; }
    // Whether results say which source they are from: with one searched
    // there's nothing to tell apart.
    bool showSources() const;
    const QList<ArtistRow>& artists() const { return artists_; }
    const QList<AlbumRow>& albums() const { return albums_; }
    const QList<TrackRow>& tracks() const { return tracks_; }
    State state() const;
    bool searching() const;
    bool failed() const { return state() == State::Failed; }
    QStringList failures() const;
    QString error() const;

    // As it's typed: the rows shown stay until the new ones are in.
    void setQuery(const QString& text);
    // A search of its own, not a query being typed (a list's filter taken here):
    // asked at once, and another query's rows don't stay meanwhile.
    void searchFor(const QString& text);
    void submit();
    void retry();
    void refresh();
    void setSourceEnabled(const QString& sourceId, bool enabled);
    void playTrack(int row);
    void dropTracks(const QString& sourceId, const QStringList& trackIds);

signals:
    void resultsChanged();
    void sourcesChanged();
    void stateChanged();

private:
    struct Request {
        quint64 token;
        bool pending = true;
        std::optional<SearchResult> result;
    };

    void refreshSources();
    void start();
    void ask(const QStringList& ids);
    Rpc::Task<void> fetch(QString sourceId, QString query, quint64 revision, quint64 token);
    void finishBatchIfReady();
    void finishBatch();
    void appendReady();
    void removeRows(const QString& sourceId);
    void clearRows();
    void notify(bool results = false, bool sources = false);

    Rpc::SourceManager& manager_;
    Sources& sourceModel_;
    Rpc::AuthStates& auth_;
    Config::Settings& settings_;
    Library::TrackStates& trackStates_;
    Covers::CoverArtCache& covers_;
    ActivePlaylist& activePlaylist_;
    Timing::Debounce debounce_;
    QTimer batchTimer_;
    QString query_;
    QString shownQuery_;
    QSet<QString> switchedOff_;
    QHash<QString, const Rpc::RpcClient*> readyClients_;
    QList<Source> sources_;
    QList<ArtistRow> artists_;
    QList<AlbumRow> albums_;
    QList<TrackRow> tracks_;
    QHash<QString, Request> requests_;
    QHash<QString, SearchResult> savedResults_;
    QHash<QString, QSet<QString>> deletedTracks_;
    QStringList initialIds_;
    QStringList ready_;
    quint64 revision_ = 0;
    quint64 nextToken_ = 0;
    bool batchOpen_ = false;
    bool refreshing_ = false;
    bool notificationPending_ = false;
    bool resultsDirty_ = false;
    bool sourcesDirty_ = false;
};

} // namespace ViewModel
