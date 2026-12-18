#pragma once

#include <QWidget>

#include "Models.h"
#include "TileSection.h"

class QLabel;
class QPushButton;
class QVariantAnimation;

namespace Covers {
class CoverArtCache;
}

namespace Ui {

// What a source tells of an artist, beside their popular tracks in
// PlaylistSheet (whose header has the name and the photo): the description,
// links, albums and similar artists in one column that scrolls. A section with
// nothing in it isn't there.
class ArtistPanel : public QWidget {
    Q_OBJECT

public:
    explicit ArtistPanel(Covers::CoverArtCache* coverCache, QWidget* parent = nullptr);

    // Another artist, from the top.
    void reset();
    // `error`: why there's nothing to show, with a button to try again.
    void setArtist(const ArtistDetails& artist, bool loading, const QString& error);

    // Only the albums and similar artists that match.
    void setFilter(const QString& filter);

signals:
    void albumActivated(const Playlist& album);
    void similarActivated(const QString& artistId, const QString& name);
    void retryRequested();
    void albumMenuRequested(const Playlist& album, const QPoint& globalPos);
    void similarMenuRequested(const SavedArtist& artist, const QPoint& globalPos);
    void albumImageRequested(const Playlist& album, const QRect& from);
    void similarImageRequested(const SavedArtist& artist, const QRect& from);

private:
    void showDescription();
    QString foldedDescription() const;
    void applyFilter();

    Covers::CoverArtCache* coverCache_;
    QWidget* scroll_ = nullptr;
    QLabel* status_ = nullptr;
    QPushButton* retryButton_ = nullptr;
    QWidget* descriptionBox_ = nullptr;
    QLabel* description_ = nullptr;
    QVariantAnimation* unfold_ = nullptr;
    QPushButton* moreButton_ = nullptr;
    TileSection links_;
    TileSection albums_;
    TileSection similar_;
    ArtistDetails artist_ {};
    QString filter_;
    bool expanded_ = false;
};

} // namespace Ui
