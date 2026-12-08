#pragma once

#include <QWidget>

#include "Models.h"

class QLabel;
class QPushButton;

namespace Covers {
class CoverArtCache;
}

namespace Ui {

class FlowLayout;

// What a source tells of an artist, beside their popular tracks in
// PlaylistSheet (whose header has the name): the photo, the description,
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

signals:
    void albumActivated(const Playlist& album);
    void similarActivated(const QString& artistId, const QString& name);
    void retryRequested();

private:
    class Banner;
    class Tile;

    // A titled section of things laid out in rows; shown by refill().
    struct Section {
        QWidget* box = nullptr;
        FlowLayout* flow = nullptr;
    };
    Section addSection(const QString& title, QWidget* column, int spacing);
    static void empty(const Section& section);
    void showDescription();

    Covers::CoverArtCache* coverCache_;
    QWidget* scroll_ = nullptr;
    Banner* banner_ = nullptr;
    QLabel* status_ = nullptr;
    QPushButton* retryButton_ = nullptr;
    QLabel* description_ = nullptr;
    QPushButton* moreButton_ = nullptr;
    Section links_;
    Section albums_;
    Section similar_;
    ArtistDetails artist_ {};
    bool expanded_ = false;
};

} // namespace Ui
