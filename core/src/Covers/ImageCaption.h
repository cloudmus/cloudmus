#pragma once

#include <QList>
#include <QString>
#include <QVariantList>

namespace Covers {

// What a picture shown large says about itself: whose or which it is, and
// where each part of that leads. Both fronts build their caption from the same
// lines, so an artist's picture, an album's and a track's read alike everywhere.
struct ImageCaption {
    enum class Kind {
        Artist,
        Album,
        Track
    };
    // What a line opens when it's clicked.
    enum class Target {
        Artist,
        Album,
        Track
    };

    struct Line {
        Target target;
        // The icon's name, as in core/resources/icons/symbols.
        QString icon;
        QString text;
    };

    Kind kind = Kind::Artist;
    QString sourceId;
    QString title;
    QString artist;
    QString album;
    QString artistId;
    QString albumId;
    QString trackId;
    QString coverUrl;
    QString largeUrl;

    // The sharper picture if there is one.
    QString bestUrl() const { return largeUrl.isEmpty() ? coverUrl : largeUrl; }
    // The title first, then what it belongs to; the parts that are empty left out.
    QList<Line> lines() const;
    // The same for QML: maps of `target` ("artist", "album", "track"), `icon`, `text`.
    QVariantList linesVariant() const;
};

} // namespace Covers
