#pragma once

#include <QElapsedTimer>
#include <QJsonArray>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>

#include <functional>

#include "Coro.h"
#include "Debounce.h"
#include "Handles.h"
#include "HttpServer.h"
#include "Throttle.h"

namespace App {
class Core;
}

namespace WebRemote {

// The system's volume where it isn't the player's own (Android).
struct VolumeControl {
    std::function<int()> level; // 0..100; -1: can't be changed, and the page shows none
    std::function<void(int)> set;
};

// What the page asks for and does (docs/web-remote.md): the player, the queue,
// search, artists and albums. Never the owner's playlists, likes, history or
// file paths: an answer is put together from named fields, not from a
// protocol object's toJson().
class Api : public QObject {
    Q_OBJECT

public:
    explicit Api(App::Core& core, QObject* parent = nullptr);

    void setKey(const QString& key);
    // "192.168.1.5:8787": for an open page to find this device by when the
    // network it was on is gone.
    void setHosts(const QStringList& hosts) { hosts_ = hosts; }
    void setVolumeControl(VolumeControl control);
    void volumeChanged(); // the system's was

    // HttpServer's handler.
    void handle(Exchange* exchange);
    // Pages open now (event streams).
    int clients() const;

signals:
    void clientsChanged();
    // A client with the key came in by this address of ours.
    void reachedBy(const QString& host);

private:
    struct SearchBatch;

    void openEvents(Exchange* exchange);
    void broadcast(const QByteArray& event, const QJsonObject& data);
    void sendPlayer();
    void queueChanged();
    void checkQueueHead();
    QJsonObject player();
    QJsonObject queueSummary() const;
    QJsonObject queuePage(qsizetype offset, qsizetype limit);
    QJsonObject track(const QString& sourceId, const Track& track);
    QJsonObject album(const QString& sourceId, const Playlist& album);
    QJsonObject artist(
        const QString& sourceId, const QString& id, const QString& name, const std::optional<QString>& coverUrl);
    QJsonArray tracks(const QString& sourceId, const QList<Track>& tracks);
    void addCover(QJsonObject& object, const QString& sourceId, const std::optional<QString>& url);
    QString sourceName(const QString& sourceId) const;

    int action(const QString& path, const QJsonObject& body);
    void search(Exchange* exchange);
    Rpc::Task<void> searchSource(std::shared_ptr<SearchBatch> batch, qsizetype index, QString query);
    Rpc::Task<void> openArtist(QPointer<Exchange> exchange, Handles::Item item);
    Rpc::Task<void> openAlbum(QPointer<Exchange> exchange, Handles::Item item);
    void cover(Exchange* exchange, const Handles::Item& item);

    App::Core& core_;
    QString key_;
    QStringList hosts_;
    VolumeControl volume_;
    Handles handles_;
    QList<QPointer<Exchange>> streams_;
    QSet<QString> reachedHosts_;
    Timing::Throttle playerThrottle_;
    Timing::Debounce queueUpdate_;
    QElapsedTimer lastPlayerEvent_;
    quint64 queueRevision_ = 1;
    quint64 headUid_ = 0;
    int savedRow_ = -1;
    qint64 playerDuration_ = 0;
};

} // namespace WebRemote
