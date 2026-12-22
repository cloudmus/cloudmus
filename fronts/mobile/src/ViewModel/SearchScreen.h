#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include "RowsModel.h"
#include "TrackListModel.h"

namespace App {
class Core;
}

namespace ViewModel {

class PlaylistScreens;

class SearchScreen : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString query READ query NOTIFY queryChanged)
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY searchingChanged)
    Q_PROPERTY(QStringList failures READ failures NOTIFY failuresChanged)
    Q_PROPERTY(bool showSources READ showSources NOTIFY showSourcesChanged)
    Q_PROPERTY(int trackCount READ trackCount NOTIFY trackCountChanged)
    Q_PROPERTY(int artistCount READ artistCount NOTIFY artistCountChanged)
    Q_PROPERTY(int albumCount READ albumCount NOTIFY albumCountChanged)

public:
    explicit SearchScreen(App::Core& core, QObject* parent = nullptr);
    void setPlaylistScreens(PlaylistScreens& screens) { playlists_ = &screens; }

    QString query() const;
    QString state() const;
    bool searching() const;
    QStringList failures() const;
    bool showSources() const;
    int trackCount() const;
    int artistCount() const;
    int albumCount() const;

    RowsModel& sourceRows() { return sourceRows_; }
    RowsModel& artistRows() { return artistRows_; }
    RowsModel& albumRows() { return albumRows_; }
    TrackListModel& trackRows() { return trackRows_; }

public slots:
    void setQuery(const QString& text);
    void searchFor(const QString& text);
    void submit();
    void retry();
    void refresh();
    void setSourceEnabled(const QString& sourceId, bool enabled);
    void openArtist(int row, int depth);
    void openAlbum(int row, int depth);
    void playRow(int row);

signals:
    void queryChanged();
    void stateChanged();
    void searchingChanged();
    void failuresChanged();
    void showSourcesChanged();
    void trackCountChanged();
    void artistCountChanged();
    void albumCountChanged();

private:
    void rebuildSources();
    void rebuildResults();
    void rebuildArtistAndAlbumRows();
    void markCurrent();
    void announceState();

    App::Core& core_;
    PlaylistScreens* playlists_ = nullptr;
    RowsModel sourceRows_;
    RowsModel artistRows_;
    RowsModel albumRows_;
    TrackListModel trackRows_;
    // Last published values, used only to decide which replicas to notify.
    QString publishedQuery_{};
    QString publishedState_{};
    bool publishedSearching_{};
    QStringList publishedFailures_{};
    bool publishedShowSources_{};
    int publishedTrackCount_{};
    int publishedArtistCount_{};
    int publishedAlbumCount_{};
};

} // namespace ViewModel
