#pragma once

#include <QList>
#include <QObject>
#include <QString>

#include "Models.h"
#include "OpenArtist.h"
#include "OpenPlaylist.h"
#include "PlaylistContext.h"

namespace App {
class PlaylistEditing;
class PlaylistTrackCache;
}
namespace Config {
class Settings;
}
namespace Covers {
class CoverArtCache;
}
namespace History {
class PlaybackHistory;
}
namespace Library {
class TrackStates;
}
namespace Rpc {
class SourceManager;
}

namespace ViewModel {

class ActivePlaylist;
class Browse;
class Messages;
class Sources;

enum class BrowsePage { None, Playlist, Source, Artist, Search };

class BrowseEntry : public QObject {
    Q_OBJECT

public:
    quint64 id() const { return id_; }
    BrowsePage page() const { return page_; }
    const QString& sourceId() const { return sourceId_; }
    const PlaylistContext& context() const { return open_.context(); }
    const QList<OpenPlaylist::Row>& rows() const { return open_.rows(); }
    bool isLoading() const { return open_.isLoading(); }
    OpenArtist& artist() { return artist_; }
    const OpenArtist& artist() const { return artist_; }
    void playRow(int row) { open_.playRow(row); }
    void playAll() { open_.playAll(); }

signals:
    void rowsChanged();
    void headerChanged();
    void loadingChanged(bool loading);
    void artistChanged();

private:
    friend class Browse;
    BrowseEntry(Browse& browse, quint64 id, BrowsePage page, QString sourceId);

    quint64 id_;
    BrowsePage page_;
    QString sourceId_;
    OpenPlaylist open_;
    OpenArtist artist_;
};

class Browse : public QObject {
    Q_OBJECT

public:
    using Page = BrowsePage;
    using Entry = BrowseEntry;
    using Row = OpenPlaylist::Row;

    Browse(Rpc::SourceManager& sourceManager, Library::TrackStates& trackStates, Covers::CoverArtCache& coverArtCache,
        History::PlaybackHistory& history, Config::Settings& settings, Sources& sources, ActivePlaylist& activePlaylist,
        App::PlaylistEditing& playlistEditing, Messages& messages, const App::PlaylistTrackCache& playlistTracks,
        QObject* parent = nullptr);

    // Every page open, the one on top last.
    const QList<Entry*>& entries() const { return stack_; }
    Entry* current() const { return stack_.isEmpty() ? nullptr : stack_.last(); }
    Page page() const { return top().page(); }
    bool hasSearchPage() const { return !stack_.isEmpty() && stack_.first()->page() == Page::Search; }
    const PlaylistContext& context() const { return top().context(); }
    const QString& sourceId() const { return top().sourceId(); }
    const QList<Row>& rows() const { return top().rows(); }
    bool isLoading() const { return top().isLoading(); }

    void openPlaylist(const QString& sourceId, const Playlist& playlist);
    void openHistory();
    void openArtist(const QString& sourceId, const QString& artistId, const QString& name);
    void openSavedArtist(const QString& sourceId, const QString& artistId, const QString& name);
    void openSavedAlbum(const QString& sourceId, const Playlist& album);
    void openAlbum(const QString& sourceId, const Playlist& album);
    OpenArtist& artist() { return top().artist(); }
    const OpenArtist& artist() const { return top().artist(); }
    void back();
    void openSource(const QString& sourceId);
    void openSearch();
    void close();
    // The source deleted these tracks: they leave the open playlist.
    void dropTracks(const QString& sourceId, const QStringList& trackIds);

    // Plays the open playlist from `row` (making it the active one).
    void playRow(int row);
    // Plays all of it — or starts it, for a radio station.
    void playAll();

    // What the sidebar has selected: the open page, else the active
    // playlist — "history", "source:<id>", "playlist:<sourceId>:<id>",
    // or empty.
    QString selectionKey() const;

signals:
    void pushed(Entry* entry);
    void popped(Entry* entry);
    void artistChanged();
    void pageChanged();
    void rowsChanged();
    void headerChanged();
    void loadingChanged(bool loading);

private:
    friend class BrowseEntry;
    Entry& top() const { return current() ? *current() : *empty_; }
    Entry* makeEntry(Page page, const QString& sourceId);
    void push(Entry* entry);
    void removeAt(qsizetype index);
    void announceCurrent();
    // As the sidebar opens one: the active playlist is on screen already.
    void showPlaylist(const PlaylistContext& context);
    void pushPlaylist(const PlaylistContext& context);
    void remember();
    void restoreFrom(const QString& sourceId, const QList<Playlist>& playlists);

    Rpc::SourceManager& sourceManager_;
    Library::TrackStates& trackStates_;
    Covers::CoverArtCache& coverArtCache_;
    History::PlaybackHistory& history_;
    Config::Settings& settings_;
    ActivePlaylist& activePlaylist_;
    Sources& sources_;
    App::PlaylistEditing& playlistEditing_;
    Messages& messages_;
    const App::PlaylistTrackCache& playlistTracks_;
    Entry* empty_;
    QList<Entry*> stack_;
    quint64 nextId_ = 1;
    // The last run's selection (a selectionKey()), until restored or
    // replaced by something the user opens.
    QString pending_;
};

} // namespace ViewModel
