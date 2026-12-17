#pragma once

#include <QCache>
#include <QHash>
#include <QString>

#include <optional>

#include "Models.h"

namespace Tests {
class WebRemoteAccessTest;
}

namespace WebRemote {

// What the page names things by: random strings handed out for the artists,
// albums, tracks, covers and sources it was shown. It can't ask for anything else, so
// not the owner's playlists, a file or a URL of its choosing. They last for the
// run, the latest used kept.
class Handles {
public:
    struct Item {
        enum class Kind { Track, Artist, Album, Cover, Source };
        Kind kind = Kind::Track;
        QString sourceId;
        Track track {}; // Kind::Track
        Playlist album {}; // Kind::Album
        QString id = { }; // an artist's id, or a cover's URL
        QString name = { }; // an artist's
    };

    explicit Handles(int capacity = 20000);

    // The same thing gets the same handle again (and its latest contents).
    QString add(const Item& item);
    // None: never given out, let go since, or of another kind.
    std::optional<Item> find(const QString& handle, Item::Kind kind);

private:
    friend class Tests::WebRemoteAccessTest;

    struct StoredItem {
        Item item;
        QString key;
        QHash<QString, QString>& byKey;
        ~StoredItem();
    };

    // Entries remove their reverse index when the cache evicts them.
    QHash<QString, QString> byKey_;
    QCache<QString, StoredItem> items_;
};

} // namespace WebRemote
