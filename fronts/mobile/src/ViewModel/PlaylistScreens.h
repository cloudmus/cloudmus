#pragma once

#include <QObject>
#include <QString>

#include <memory>
#include <vector>

#include "ArtistScreen.h"
#include "PlaylistScreen.h"

namespace App {
class Core;
}

namespace ViewModel {

// A Playlist screen for each page of the stack it can be on: a folder's
// subfolder opens as a page over its parent's, and the parent's own screen
// keeps its rows (and the page its place in them) for when it's back on top.
// The levels are made up front, so that each can be offered to another
// process under a name of its own.
class PlaylistScreens : public QObject {
    Q_OBJECT

public:
    static constexpr int kLevels = 8;

    explicit PlaylistScreens(App::Core& core, QObject* parent = nullptr);

    // `depth` clamped to the levels there are.
    PlaylistScreen& at(int depth);
    ArtistScreen& artistAt(int depth);
    static int levelFor(int depth);
    static bool canOpen(int depth) { return depth >= 0 && depth < kLevels; }
    void openAlbum(int depth, const QString& sourceId, const Playlist& album);

public slots:
    void openArtist(int depth, const QString& sourceId, const QString& artistId, const QString& name);
    void openAlbum(int depth, const QString& sourceId, const QString& albumId, const QString& title);
    void openArtistAlbum(int fromDepth, const QString& albumId, int depth);
    void openAlbumArtist(int fromDepth, const QString& artistId, int depth);
    void openSimilar(int fromDepth, const QString& artistId, int depth);
    // A folder of the playlist at `fromDepth`, opened at the level over it.
    void openFolder(int fromDepth, const QString& playlistId);
    // The page at `depth` is gone: its screen lets go of its rows.
    void close(int depth);

private:
    std::vector<std::unique_ptr<PlaylistScreen>> levels_;
    std::vector<std::unique_ptr<ArtistScreen>> artists_;
};

} // namespace ViewModel
