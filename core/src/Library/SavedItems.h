#pragma once

#include <QHash>
#include <QObject>

#include <memory>
#include <variant>

#include "Coro.h"
#include "Models.h"
#include "Outbox.h"

namespace Covers {
class CoverArtCache;
}
namespace Rpc {
class SourceManager;
}
namespace ViewModel {
class Messages;
}

namespace Library {

class SavedItems : public QObject {
    Q_OBJECT

public:
    enum class Kind {
        Artist,
        Album
    };

    SavedItems(Rpc::SourceManager& sources, Covers::CoverArtCache& covers, App::Outbox& outbox,
        ViewModel::Messages& messages, QString filePath, QObject* parent = nullptr);

    QList<SavedArtist> artists(const QString& sourceId) const;
    QList<Playlist> albums(const QString& sourceId) const;
    bool isSaved(const QString& sourceId, Kind kind, const QString& id) const;
    bool canSave(const QString& sourceId, Kind kind) const;
    void setSaved(const QString& sourceId, const SavedArtist& artist, bool saved);
    void setSaved(const QString& sourceId, const Playlist& album, bool saved);
    void refresh(const QString& sourceId);
    void removeRemote(const QString& sourceId);

signals:
    void changed(const QString& sourceId);

private:
    using Item = std::variant<SavedArtist, Playlist>;
    struct Change {
        Item item;
        bool saved;
        quint64 version;
    };
    struct Source {
        // Confirmed server state is the rollback point for both kinds of pending writes.
        QList<SavedArtist> artists;
        QList<Playlist> albums;
        QList<SavedArtist> localArtists;
        QList<Playlist> localAlbums;
        // The Outbox persists the wire params. Keep the row data it cannot carry.
        QHash<QString, Item> queued;
        QHash<QString, Change> pending;
        bool remoteArtists = false;
        bool remoteAlbums = false;
        quint64 session = 0;
        quint64 version = 0;
    };

    static QString key(Kind kind, const QString& id);
    static Kind kindOf(const Item& item);
    bool remote(const QString& sourceId, Kind kind) const;
    void set(QString sourceId, Item item, bool saved);
    Rpc::Task<void> send(QString sourceId, Change change, quint64 session, std::shared_ptr<Rpc::Sequence> sequence);
    Rpc::Task<void> fetch(QString sourceId, bool artists, bool albums, quint64 version);
    void settle(const App::Outbox::Item& item, bool delivered, const QString& error);
    void assignCover(const QString& sourceId, const Item& item);
    void load();
    void save() const;

    Rpc::SourceManager& sources_;
    Covers::CoverArtCache& covers_;
    App::Outbox& outbox_;
    ViewModel::Messages& messages_;
    QString filePath_;
    QHash<QString, Source> state_;
    QHash<QPair<QString, QString>, std::weak_ptr<Rpc::Sequence>> sequences_;
};

} // namespace Library
