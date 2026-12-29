#pragma once

#include <QList>
#include <QString>

#include "Models.h"

namespace ViewModel {

// What there is to read about an album, for its page: empty for any other
// playlist, and for an album its source says nothing of.
struct AlbumAbout {
    QString description; // plain text
    QList<ArtistLink> links; // only what a browser may be sent to

    bool isEmpty() const { return description.isEmpty() && links.isEmpty(); }
};

AlbumAbout albumAbout(const Playlist& playlist);

} // namespace ViewModel
