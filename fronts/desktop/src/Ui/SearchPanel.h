#pragma once

#include <QScrollArea>

#include "Search.h"
#include "TileSection.h"

namespace Covers {
class CoverArtCache;
}

namespace Ui {

class SearchPanel : public QScrollArea {
    Q_OBJECT

public:
    explicit SearchPanel(Covers::CoverArtCache* covers, QWidget* parent = nullptr);

    void setResults(const QList<ViewModel::Search::ArtistRow>& artists,
        const QList<ViewModel::Search::AlbumRow>& albums);
    void setSources(const QList<ViewModel::Search::Source>& sources);
    bool hasResults() const;
    void focusFirstResult();

signals:
    void artistActivated(const QString& sourceId, const QString& artistId, const QString& name);
    void albumActivated(const QString& sourceId, const Playlist& album);
    void artistMenuRequested(const QString& sourceId, const SavedArtist& artist, const QPoint& globalPos);
    void albumMenuRequested(const QString& sourceId, const Playlist& album, const QPoint& globalPos);

private:
    void updateBadges();

    Covers::CoverArtCache* covers_;
    TileSection artists_;
    TileSection albums_;
    QHash<QString, QString> badges_;
};

} // namespace Ui
