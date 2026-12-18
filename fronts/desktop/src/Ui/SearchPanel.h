#pragma once

#include <QScrollArea>
#include <functional>

#include "Search.h"
#include "TileSection.h"

namespace Covers {
class CoverArtCache;
}

namespace Ui {

class PictureTile;

class SearchPanel : public QScrollArea {
    Q_OBJECT

public:
    explicit SearchPanel(Covers::CoverArtCache* covers, QWidget* parent = nullptr);

    void setResults(const QList<ViewModel::Search::ArtistRow>& artists,
        const QList<ViewModel::Search::AlbumRow>& albums);
    void setSources(const QList<ViewModel::Search::Source>& sources, bool showSources);
    bool hasResults() const;
    // To the top, the sections folded: for the results of another query.
    void showFromTop();
    void focusFirstResult();

signals:
    void artistActivated(const QString& sourceId, const QString& artistId, const QString& name);
    void albumActivated(const QString& sourceId, const Playlist& album);
    void artistMenuRequested(const QString& sourceId, const SavedArtist& artist, const QPoint& globalPos);
    void albumMenuRequested(const QString& sourceId, const Playlist& album, const QPoint& globalPos);
    void artistImageRequested(const QString& sourceId, const SavedArtist& artist, const QRect& from);
    void albumImageRequested(const QString& sourceId, const Playlist& album, const QRect& from);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // What a section shows, in this order: the tiles it has for the same
    // `keys` stay as they are (their pictures don't fade in again), the rest
    // go, and `make` makes the new ones.
    void fill(TileSection& section, const QStringList& keys, const std::function<PictureTile*(int)>& make);
    void updateBadges();

    Covers::CoverArtCache* covers_;
    TileSection artists_;
    TileSection albums_;
    QHash<QString, QString> badges_;
};

} // namespace Ui
