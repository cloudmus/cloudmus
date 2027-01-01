#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>

#include <functional>

#include "Coro.h"
#include "Debounce.h"
#include "Handles.h"
#include "HttpServer.h"
#include "Settings.h"
#include "Speakers.h"
#include "Throttle.h"

namespace App {
class Core;
}

namespace WebRemote {

// The system's volume where it isn't the player's own (Android). It's what the
// remote sets while this device plays alone. With other speakers it's this
// one's only, as theirs are, and the remote sets the player's own for them all.
struct VolumeControl {
    std::function<int()> level; // 0..100; -1: use the player's own volume
    std::function<void(int)> set;
};

struct GuestInfo {
    QString id;
    QString emoji;
    QString peerIp;

    bool operator==(const GuestInfo&) const = default;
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
    void setSpeakersAllowed(bool allowed);
    QVariantList speakerMembers() const;
    const QHash<QString, DeliveryLoad::State>& speakerLoads() const { return speakers_.loads(); }
    void setSpeakerFormat(const QString& format) { speakers_.setFormat(format); }
    void setOwnSpeakerPlace(const QString& place) { speakers_.setOwnPlace(place); }
    void setOwnSpeakerOffset(double ms) { speakers_.setOwnOffset(ms); }
    void setOwnSpeakerTrim(int percent) { speakers_.setOwnTrim(percent); }
    void testSpeaker(const QString& clientId);
    const QStringList& testedSpeakers() const { return speakers_.tested(); }
    void setGuestSpeaker(const QString& clientId, const QJsonObject& settings);
    // Switches the guest's part as a speaker. Only its page can start the sound,
    // so to switch it on is to ask the page.
    void setGuestIsSpeaker(const QString& clientId, bool on);
    void clearSpeakers() { speakers_.clear(); }
    // Nothing has played for long, and nobody has asked for anything. A page
    // left open somewhere isn't a reason to keep the device from sleeping.
    bool resting() const { return resting_; }
    // Something happens: not resting now, and not for a while.
    void stayAwake();
    void setRestAfter(int ms);
    const QVariantMap& calibration() const { return speakers_.calibration(); }
    bool calibrationAvailable() const { return speakers_.calibrationAvailable(); }
    QVariantList microphones() const { return speakers_.microphones(); }
    void startCalibration(const QString& microphone);
    void cancelCalibration() { speakers_.cancelCalibration(); }
    const QVariantMap& syncCheck() const { return speakers_.syncCheck().status(); }
    double syncCheckLevel() const { return speakers_.syncCheck().level(); }
    void setSyncCheck(bool on) { speakers_.syncCheck().setOn(on); }
    void setSyncCheckMicrophone(const QString& id) { speakers_.syncCheck().setMicrophone(id); }
    void setCalibrationCapture(std::unique_ptr<MicrophoneCapture> capture)
    {
        speakers_.setCalibrationCapture(std::move(capture));
    }
    // "192.168.1.5:8787": for an open page to find this device by when the
    // network it was on is gone.
    void setHosts(const QStringList& hosts) { hosts_ = hosts; }
    void setVolumeControl(VolumeControl control);
    void setPlayerVolume(int percent);
    void volumeChanged(); // the system's was
    // The one the remote sets; -1: it sets the player's own, as there is no
    // other or speakers play along.
    int systemVolume() const;

    // HttpServer's handler.
    void handle(Exchange* exchange);
    // Connected guests (unique clients with open event streams).
    int clients() const;
    QList<GuestInfo> connectedGuests() const;

    const QList<Config::BlockedRemoteGuest>& blockedGuests() const { return blocked_; }
    void setBlockedGuests(const QList<Config::BlockedRemoteGuest>& guests);
    void disconnectGuest(const QString& clientId);
    void blockGuest(const QString& clientId);
    void unblockGuest(const QString& blockId);

signals:
    void restingChanged();
    void clientsChanged();
    void guestsChanged();
    void speakerMembersChanged();
    void speakerLoadsChanged();
    void calibrationChanged();
    void syncCheckChanged();
    void syncCheckLevelChanged();
    void testedSpeakersChanged();
    // A guest found too quiet has turned its volume up.
    void calibrationRequested();
    void blockedGuestsChanged();
    void guestActivity(const QString& clientId, const QString& emoji, const QString& text);
    // A client with the key came in by this address of ours.
    void reachedBy(const QString& host);

private:
    struct SearchBatch;
    struct GuestSession {
        QString id;
        QString emoji;
        QString peerIp;
        QList<QPointer<Exchange>> streams;
    };

    void setResting(bool resting);
    bool isBlocked(const QString& clientId, const QString& peerIp) const;
    qsizetype findGuest(const QString& clientId) const;
    void handleSpeaker(Exchange* exchange, const QString& clientId);
    void openEvents(Exchange* exchange, const QString& clientId, const QString& peerIp);
    void removeStream(const QString& clientId, const QPointer<Exchange>& stream);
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
    QString sourceHandle(const QString& sourceId);
    int playerVolume() const;

    int action(const QString& path, const QJsonObject& body, QString& activityText);
    void search(Exchange* exchange);
    Rpc::Task<void> searchSource(std::shared_ptr<SearchBatch> batch, qsizetype index, QString query);
    void openTrack(Exchange* exchange, const Handles::Item& item);
    void savedAlbum(Exchange* exchange, const Handles::Item& item);
    void sourceIcon(Exchange* exchange, const Handles::Item& item);
    Rpc::Task<void> openArtist(QPointer<Exchange> exchange, Handles::Item item);
    Rpc::Task<void> openAlbum(QPointer<Exchange> exchange, Handles::Item item);
    void cover(Exchange* exchange, const Handles::Item& item);

    App::Core& core_;
    Speakers speakers_;
    QString key_;
    QStringList hosts_;
    VolumeControl volume_;
    Handles handles_;
    QList<QPointer<Exchange>> streams_;
    QList<GuestSession> guests_;
    QList<Config::BlockedRemoteGuest> blocked_;
    QSet<QString> disconnectedIds_;
    QHash<QString, QString> guestEmojis_;
    quint64 nextAnonymousId_ = 1;
    QSet<QString> reachedHosts_;
    Timing::Throttle playerThrottle_;
    Timing::Debounce queueUpdate_;
    QTimer restTimer_;
    bool resting_ = false;
    QElapsedTimer lastPlayerEvent_;
    quint64 queueRevision_ = 1;
    quint64 headUid_ = 0;
    int savedRow_ = -1;
    qint64 playerDuration_ = 0;
};

} // namespace WebRemote
