#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QStringList>
#include <QVariantList>

#include <functional>

#include "Addresses.h"
#include "Api.h"
#include "Guests.h"
#include "HttpServer.h"

namespace App {
class Core;
}

namespace ViewModel {

// The web remote (docs/web-remote.md) as a view sets it up: on or off, the
// links to open it by, and the connected/blocked guests.
//
// Plain types, slots and a notify signal per property: on mobile this is
// reached through a Qt Remote Objects replica.
class RemoteControl : public QObject {
    Q_OBJECT
    // The setting; off by default. running: it is on and listening.
    Q_PROPERTY(bool enabled READ enabled NOTIFY enabledChanged)
    Q_PROPERTY(bool speakersAllowed READ speakersAllowed NOTIFY speakersAllowedChanged)
    Q_PROPERTY(QString speakerFormat READ speakerFormat WRITE setSpeakerFormat NOTIFY speakerFormatChanged)
    // [{id, name}]: what it can be.
    Q_PROPERTY(QVariantList speakerFormats READ speakerFormats NOTIFY speakerFormatsChanged)
    Q_PROPERTY(QVariantList speakers READ speakers NOTIFY speakersChanged)
    // How busy the network is with each guest's sound, by id: {percent,
    // strained, text}; strained: its sound broke off or is about to. Those that haven't fetched anything lately aren't in it.
    Q_PROPERTY(QVariantMap speakerLoads READ speakerLoads NOTIFY speakerLoadsChanged)
    // The worst of them and what all take together: {percent, strained,
    // overloaded, text, hint}; overloaded: the network is what doesn't keep up,
    // `hint`: what's wrong and what to do, only while strained. Empty: unknown.
    Q_PROPERTY(QVariantMap speakerNetwork READ speakerNetwork NOTIFY speakerLoadsChanged)
    // Whose test sound is heard now, by their ids.
    Q_PROPERTY(QStringList testedSpeakers READ testedSpeakers NOTIFY testedSpeakersChanged)
    Q_PROPERTY(QVariantMap calibration READ calibration NOTIFY calibrationChanged)
    // Its outcome, or what to do meanwhile, in words; empty before the first.
    Q_PROPERTY(QString calibrationHint READ calibrationHint NOTIFY calibrationHintChanged)
    Q_PROPERTY(bool calibrationAvailable READ calibrationAvailable CONSTANT)
    Q_PROPERTY(QVariantList microphones READ microphones NOTIFY microphonesChanged)
    // Keeps the speakers in step while the music plays, by a sound nobody hears
    // under it; off by default, as it listens to the room.
    Q_PROPERTY(bool syncCheck READ syncCheck WRITE setSyncCheck NOTIFY syncCheckChanged)
    Q_PROPERTY(QString syncCheckHint READ syncCheckHint NOTIFY syncCheckHintChanged)
    // Whether the microphone is on just now, for the calibration or the check:
    // "listening", "looking" (it's off, what was heard is being worked out) or
    // empty; and that in words.
    Q_PROPERTY(QString microphoneUse READ microphoneUse NOTIFY microphoneUseChanged)
    Q_PROPERTY(QString microphoneUseText READ microphoneUseText NOTIFY microphoneUseChanged)
    // What it hears during the check, 0 to 1; the calibration has a `level` of its own.
    Q_PROPERTY(double syncCheckLevel READ syncCheckLevel NOTIFY syncCheckLevelChanged)
    // What the owner had better know of at once: a speaker that fell silent, or
    // the network. Empty: nothing.
    Q_PROPERTY(QString speakerTrouble READ speakerTrouble NOTIFY speakerTroubleChanged)
    Q_PROPERTY(QString microphone READ microphone NOTIFY microphoneChanged)
    Q_PROPERTY(QVariantList speakerPlaces READ speakerPlaces NOTIFY speakerPlacesChanged)
    Q_PROPERTY(int speakerOffsetMaxMs READ speakerOffsetMaxMs CONSTANT)
    Q_PROPERTY(int speakerOffsetStepMs READ speakerOffsetStepMs CONSTANT)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    // "http://192.168.1.5:8787/#<key>", one for each address of this device,
    // the likeliest to be reached first; empty while not running or with no
    // network. Which one a guest can open isn't known: the view shows one and
    // offers the next. It keeps to the link it shows while that is in the
    // list, whatever its place in it becomes.
    Q_PROPERTY(QStringList links READ links NOTIFY linksChanged)
    Q_PROPERTY(QString shownLink READ shownLink NOTIFY shownLinkChanged)
    Q_PROPERTY(int shownIndex READ shownIndex NOTIFY shownIndexChanged)
    Q_PROPERTY(int port READ port NOTIFY portChanged)
    // Connected guests now.
    Q_PROPERTY(int clients READ clients NOTIFY clientsChanged)
    // Connected guests: list of {id, emoji, address} maps.
    Q_PROPERTY(QVariantList connectedGuests READ connectedGuests NOTIFY connectedGuestsChanged)
    // Persisted blocked guests: list of {id, emoji, address} maps.
    Q_PROPERTY(QVariantList blockedGuests READ blockedGuests NOTIFY blockedGuestsChanged)
    Q_PROPERTY(int inlineGuestLimit READ inlineGuestLimit NOTIFY inlineGuestLimitChanged)
    Q_PROPERTY(int activityDisplaySeconds READ activityDisplaySeconds NOTIFY activityDisplaySecondsChanged)
    Q_PROPERTY(int activityDisplayMinSeconds READ activityDisplayMinSeconds NOTIFY activityDisplayMinSecondsChanged)
    Q_PROPERTY(int activityDisplayMaxSeconds READ activityDisplayMaxSeconds NOTIFY activityDisplayMaxSecondsChanged)
    Q_PROPERTY(int activityDisplayMs READ activityDisplayMs NOTIFY activityDisplayMsChanged)
    // Why it isn't running though enabled; empty otherwise.
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)

public:
    static constexpr quint16 kDefaultPort = 8787;

    explicit RemoteControl(App::Core& core, QObject* parent = nullptr);
    ~RemoteControl() override;

    bool enabled() const;
    bool speakersAllowed() const;
    QString speakerFormat() const;
    QVariantList speakerFormats() const;
    const QVariantList& speakers() const { return speakers_; }
    QVariantMap speakerLoads() const;
    QVariantMap speakerNetwork() const;
    const QString& speakerTrouble() const { return speakerTrouble_; }
    QVariantList speakerPlaces() const;
    const QStringList& testedSpeakers() const { return api_.testedSpeakers(); }
    const QVariantMap& calibration() const { return api_.calibration(); }
    const QString& calibrationHint() const { return calibrationHint_; }
    bool calibrationAvailable() const { return api_.calibrationAvailable(); }
    const QVariantList& microphones() const { return microphones_; }
    QString microphone() const;
    QString microphoneUse() const { return microphoneUse_; }
    QString microphoneUseText() const;
    double syncCheckLevel() const { return api_.syncCheckLevel(); }
    bool syncCheck() const;
    // How it's getting on; empty while it's off.
    const QString& syncCheckHint() const { return syncCheckHint_; }
    void setCalibrationCapture(std::unique_ptr<WebRemote::MicrophoneCapture> capture);
    int speakerOffsetMaxMs() const { return WebRemote::speakerOffsetMaxMs; }
    int speakerOffsetStepMs() const { return WebRemote::speakerOffsetStepMs; }
    bool running() const;
    const QStringList& links() const { return links_; }
    QString shownLink() const;
    int shownIndex() const { return shownIndex_; }
    int port() const;
    int clients() const;
    // WebRemote::Api::resting(). Not for views: it's what the platform holds
    // the device awake by.
    bool resting() const { return api_.resting(); }
    void setRestAfter(int ms) { api_.setRestAfter(ms); }
    QVariantList connectedGuests() const;
    QVariantList blockedGuests() const;
    int inlineGuestLimit() const { return WebRemote::kInlineGuestLimit; }
    int activityDisplaySeconds() const;
    int activityDisplayMinSeconds() const { return WebRemote::kActivityDisplayMinSeconds; }
    int activityDisplayMaxSeconds() const { return WebRemote::kActivityDisplayMaxSeconds; }
    int activityDisplayMs() const { return activityDisplaySeconds() * 1000; }
    const QString& error() const { return error_; }

    // This device's addresses, the likeliest first, where the platform knows
    // better than WebRemote::rank() (Android's LocalAddresses.java).
    void setAddressProvider(std::function<QStringList()> provider);
    void setVolumeControl(WebRemote::VolumeControl control);
    void systemVolumeChanged();
    // Whether the remote sets the device's volume (VolumeControl), not the player's.
    bool hasSystemVolume() const { return api_.systemVolume() >= 0; }

public slots:
    void setEnabled(bool on);
    void setSpeakersAllowed(bool allowed);
    void setSpeakerFormat(QString format);
    void setSpeakerPlace(QString id, QString place);
    void setSpeakerOffset(QString id, double ms);
    void setSpeakerVolume(QString id, int percent);
    // Whether a guest's device plays the sound along.
    void setGuestIsSpeaker(QString id, bool on);
    // Plays a short sound there, over the music.
    void testSpeaker(QString id);
    void refreshMicrophones();
    void setMicrophone(QString id);
    void setSyncCheck(bool on);
    void startCalibration();
    void cancelCalibration();
    // A new key: the links given out before stop working, open pages too.
    void newCode();
    void showNextLink();
    // The addresses anew. A view calls it every few seconds while it shows
    // the links: a hotspot coming up isn't told of everywhere.
    void refreshAddresses();
    void disconnectGuest(const QString& clientId);
    void blockGuest(const QString& clientId);
    void unblockGuest(const QString& blockId);
    void setActivityDisplaySeconds(int seconds);

signals:
    void enabledChanged();
    void speakersAllowedChanged();
    void speakerFormatChanged();
    void speakerFormatsChanged();
    void speakerLoadsChanged();
    void speakersChanged();
    void calibrationChanged();
    void testedSpeakersChanged();
    void calibrationHintChanged();
    void microphonesChanged();
    void microphoneChanged();
    void syncCheckChanged();
    void syncCheckHintChanged();
    void syncCheckLevelChanged();
    void microphoneUseChanged();
    void speakerTroubleChanged();
    void speakerPlacesChanged();
    void runningChanged();
    void linksChanged();
    void shownLinkChanged();
    void shownIndexChanged();
    void portChanged();
    void clientsChanged();
    void restingChanged();
    void connectedGuestsChanged();
    void blockedGuestsChanged();
    void guestActivity(const QString& clientId, const QString& emoji, const QString& text);
    void inlineGuestLimitChanged();
    void activityDisplaySecondsChanged();
    void activityDisplayMinSecondsChanged();
    void activityDisplayMaxSecondsChanged();
    void activityDisplayMsChanged();
    void errorChanged();

private:
    void start();
    void stop();
    void updateLinks();
    void setError(const QString& error);
    void refreshInterfaces();
    void updateSpeakers();
    void updateCalibrationHint();
    void updateSyncCheckHint();
    void updateMicrophoneUse();
    void updateSpeakerTrouble();
    QString describeSpeakerTrouble() const;
    QString describeSyncCheck() const;
    QString speakerName(const QString& id) const;
    QString describeCalibration() const;

    App::Core& core_;
    WebRemote::Api api_;
    WebRemote::HttpServer server_;
    QVariantList speakers_;
    QVariantList microphones_;
    QString calibrationHint_;
    QString syncCheckHint_;
    QString microphoneUse_;
    QString speakerTrouble_;
    std::function<QStringList()> addressProvider_;
    QList<WebRemote::Interface> interfaces_;
    QElapsedTimer interfacesAge_;
    QStringList links_;
    QStringList hosts_;
    int shownIndex_ = -1;
    QString error_;
};

} // namespace ViewModel
