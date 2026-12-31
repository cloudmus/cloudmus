#include "RemoteControl.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QLocale>
#include <QVariantMap>

#include <algorithm>
#include <cmath>

#include "Core.h"
#include "Key.h"

namespace ViewModel {

namespace {
constexpr int kInterfaceRefreshMs = 5000;
}

RemoteControl::RemoteControl(App::Core& core, QObject* parent)
    : QObject(parent)
    , core_(core)
    , api_(core)
{
    server_.setHandler([this](WebRemote::Exchange* exchange) { api_.handle(exchange); });
    server_.setPeerFilter([this](const QHostAddress& peer) {
        if (!interfacesAge_.isValid() || interfacesAge_.hasExpired(kInterfaceRefreshMs))
            refreshInterfaces();
        return WebRemote::isLocalPeer(peer, interfaces_);
    });
    api_.setSpeakersAllowed(speakersAllowed());
    api_.setOwnSpeakerPlace(core_.settings().webRemoteSpeakerPlace());
    api_.setOwnSpeakerOffset(core_.settings().webRemoteSpeakerOffsetMs());
    speakers_ = api_.speakerMembers();
    connect(&api_, &WebRemote::Api::speakerMembersChanged, this, &RemoteControl::updateSpeakers);
    connect(&api_, &WebRemote::Api::calibrationChanged, this, [this] {
        updateCalibrationHint();
        updateMicrophoneUse();
        emit calibrationChanged();
    });
    connect(&api_, &WebRemote::Api::testedSpeakersChanged, this, &RemoteControl::testedSpeakersChanged);
    connect(&api_, &WebRemote::Api::calibrationRequested, this, &RemoteControl::startCalibration);
    connect(&core_.translator(), &I18n::Translator::languageChanged, this, &RemoteControl::speakerPlacesChanged);
    connect(&core_.translator(), &I18n::Translator::languageChanged, this, &RemoteControl::speakerFormatsChanged);
    connect(&core_.translator(), &I18n::Translator::languageChanged, this, &RemoteControl::speakerLoadsChanged);
    connect(&api_, &WebRemote::Api::speakerLoadsChanged, this, &RemoteControl::speakerLoadsChanged);
    connect(&core_.translator(), &I18n::Translator::languageChanged, this, &RemoteControl::updateCalibrationHint);
    connect(&core_.translator(), &I18n::Translator::languageChanged, this, &RemoteControl::updateSyncCheckHint);
    connect(&api_, &WebRemote::Api::syncCheckChanged, this, &RemoteControl::updateSyncCheckHint);
    connect(&api_, &WebRemote::Api::syncCheckChanged, this, &RemoteControl::updateMicrophoneUse);
    connect(&api_, &WebRemote::Api::syncCheckLevelChanged, this, &RemoteControl::syncCheckLevelChanged);
    connect(&core_.translator(), &I18n::Translator::languageChanged, this, &RemoteControl::microphoneUseChanged);
    // By the speakers' names, the language and the last check too, all of which change the hint.
    for (const auto changed : { &RemoteControl::speakerLoadsChanged, &RemoteControl::speakersChanged,
             &RemoteControl::syncCheckHintChanged, &RemoteControl::syncCheckChanged })
        connect(this, changed, this, &RemoteControl::updateSpeakerTrouble);
    api_.setSyncCheckMicrophone(microphone());
    api_.setSyncCheck(syncCheck());
    api_.setBlockedGuests(core_.settings().webRemoteBlockedGuests());
    connect(&api_, &WebRemote::Api::clientsChanged, this, &RemoteControl::clientsChanged);
    connect(&api_, &WebRemote::Api::restingChanged, this, &RemoteControl::restingChanged);
    connect(&api_, &WebRemote::Api::guestsChanged, this, &RemoteControl::connectedGuestsChanged);
    connect(&api_, &WebRemote::Api::blockedGuestsChanged, this, [this] {
        core_.settings().setWebRemoteBlockedGuests(api_.blockedGuests());
        emit blockedGuestsChanged();
    });
    connect(&api_, &WebRemote::Api::guestActivity, this, &RemoteControl::guestActivity);
    connect(&api_, &WebRemote::Api::reachedBy, this, [this](const QString& host) {
        core_.settings().setWebRemoteHost(QUrl(QStringLiteral("http://") + host).host());
        updateLinks();
    });
    if (enabled())
        start();
}

RemoteControl::~RemoteControl()
{
    disconnect(&api_, nullptr, this, nullptr);
    server_.close();
}

bool RemoteControl::enabled() const { return core_.settings().webRemoteEnabled(); }
QString RemoteControl::speakerFormat() const { return core_.settings().webRemoteSpeakerFormat(); }
bool RemoteControl::speakersAllowed() const { return core_.settings().webRemoteSpeakersAllowed(); }

QVariantList RemoteControl::speakerPlaces() const
{
    QVariantList places;
    for (const auto& place : WebRemote::speakerPlaces()) {
        places.append(QVariantMap { { "place", QString::fromLatin1(place.id) },
            { "name", QCoreApplication::translate("WebRemote", place.name) } });
    }
    return places;
}

QVariantList RemoteControl::speakerFormats() const
{
    const auto format = [](WebRemote::SoundFormat format, const QString& name) {
        return QVariantMap { { "id", QString(WebRemote::soundFormat(format).name) }, { "name", name } };
    };
    //: How the sound goes to the speakers; Opus and FLAC are names
    return { format(WebRemote::SoundFormat::Opus, tr("Opus: light")),
        //: How the sound goes to the speakers; Opus and FLAC are names
        format(WebRemote::SoundFormat::Flac, tr("FLAC: lossless")) };
}

QVariantMap RemoteControl::speakerLoads() const
{
    QVariantMap loads;
    const auto& states = api_.speakerLoads();
    for (auto it = states.cbegin(); it != states.cend(); ++it) {
        loads.insert(it.key(),
            QVariantMap { { "percent", it->percent }, { "strained", it->strained() },
                { "text", tr("%1%").arg(it->percent) } });
    }
    return loads;
}

QVariantMap RemoteControl::speakerNetwork() const
{
    const auto& states = api_.speakerLoads();
    if (states.isEmpty())
        return { };
    int percent = 0;
    double mbps = 0;
    bool overloaded = false;
    QStringList broken;
    for (auto it = states.cbegin(); it != states.cend(); ++it) {
        percent = std::max(percent, it->percent);
        mbps += it->mbps;
        overloaded |= it->overloaded;
        if (it->losing)
            broken.append(speakerName(it.key()));
    }
    QString hint;
    if (overloaded) {
        hint = speakerFormat() == WebRemote::soundFormat(WebRemote::SoundFormat::Opus).name
            ? tr("The network doesn't keep up: the sound may break off. Move this device to 5 GHz Wi-Fi or a cable, or "
                 "the speakers closer to the router.")
            : tr("The network doesn't keep up: the sound may break off. Choose Opus in the settings, or move this device "
                 "to 5 GHz Wi-Fi or a cable.");
    } else if (!broken.isEmpty()) {
        broken.sort();
        hint = tr("The sound has just broken off: %1. If it does so again, bring that device closer to the router.")
                   .arg(broken.join(QStringLiteral(" ")));
    }
    return { { "percent", percent }, { "strained", overloaded || !broken.isEmpty() }, { "overloaded", overloaded },
        //: How busy the network is, and how much goes through it: "35% · 0.9 Mbit/s"
        { "text", tr("%1% · %2 Mbit/s").arg(percent).arg(QLocale().toString(mbps, 'f', 1)) }, { "hint", hint } };
}

void RemoteControl::updateMicrophoneUse()
{
    QString use;
    if (api_.calibration().value("state") == QLatin1String("running"))
        use = QStringLiteral("listening");
    else if (const auto state = api_.syncCheck().value("state").toString(); state == u"listening" || state == u"looking")
        use = state;
    if (microphoneUse_ == use)
        return;
    microphoneUse_ = use;
    emit microphoneUseChanged();
}

QString RemoteControl::microphoneUseText() const
{
    if (microphoneUse_ == u"listening")
        return tr("The microphone is listening to the speakers.");
    if (microphoneUse_ == u"looking")
        return tr("Working out what the microphone heard.");
    return { };
}

void RemoteControl::updateSpeakerTrouble()
{
    auto trouble = describeSpeakerTrouble();
    if (speakerTrouble_ == trouble)
        return;
    speakerTrouble_ = std::move(trouble);
    emit speakerTroubleChanged();
}

QString RemoteControl::describeSpeakerTrouble() const
{
    QStringList silent;
    const auto found = syncCheck() ? api_.syncCheck().value("speakers").toMap() : QVariantMap();
    for (auto iter = found.cbegin(); iter != found.cend(); ++iter) {
        const auto name = speakerName(iter.key());
        if (!name.isEmpty() && iter->toMap().value("found") == QLatin1String("silent"))
            silent.append(name);
    }
    if (silent.isEmpty())
        return speakerNetwork().value("hint").toString();
    silent.sort();
    return tr("Plays but isn't heard: %1. See whether that speaker is on, its volume up and its Bluetooth connected.")
        .arg(silent.join(QLatin1Char(' ')));
}

void RemoteControl::updateSpeakers()
{
    auto speakers = api_.speakerMembers();
    if (speakers_ == speakers)
        return;
    speakers_ = std::move(speakers);
    emit speakersChanged();
    updateCalibrationHint();
    updateSyncCheckHint();
}

void RemoteControl::updateCalibrationHint()
{
    auto hint = describeCalibration();
    if (calibrationHint_ == hint)
        return;
    calibrationHint_ = std::move(hint);
    emit calibrationHintChanged();
}

QString RemoteControl::describeCalibration() const
{
    const auto& calibration = api_.calibration();
    const auto state = calibration.value("state").toString();
    const auto error = calibration.value("error").toString();
    const auto named = [&](const char* key) {
        QStringList names;
        const auto ids = calibration.value(key).toStringList();
        for (const auto& item : speakers_) {
            const auto id = item.toMap().value("id").toString();
            if (ids.contains(id))
                names.append(speakerName(id));
        }
        return names.join(QStringLiteral(", "));
    };
    // Whether the noise got in the way of one of them.
    const auto noisy = [&](const char* key) {
        const auto measured = calibration.value("signals").toMap();
        const auto ids = calibration.value(key).toStringList();
        return std::any_of(ids.cbegin(), ids.cend(),
            [&](const QString& id) { return !measured.value(id).toMap().value("good").toBool(); });
    };
    const auto tooNoisy = [&](const char* key) {
        return tr("Too much noise to measure this one: %1. Make it quieter around, turn it up or bring the microphone "
                  "closer, and adjust again.")
            .arg(named(key));
    };
    const bool silent = calibration.value("silent").toBool();
    if (silent && (state == u"running" || error == u"not_heard"))
        return tr("Nothing at all comes from the microphone. Check that it's on and not muted, or choose another one "
                  "under the button that adjusts them.");
    if (state == u"running")
        return tr("Keep the microphone where you listen. The speakers play all at once: the higher the "
                  "knocks, the nearer the end.");
    if (state == u"done") {
        if (const auto quiet = named("quiet"); !quiet.isEmpty())
            return tr("Adjusted: all are equally loud. %1 can't go any louder, so the others were turned down to it. For "
                      "more loudness turn it up there, on the device or on its speaker, and adjust again.")
                .arg(quiet);
        return tr("Adjusted: all the speakers are heard together and equally loud where the microphone is.");
    }
    if (error == u"no_track")
        return tr("Play something first: the notes sound in place of the music.");
    if (error == u"no_microphone")
        return tr("No microphone found.");
    if (error == u"microphone_denied")
        return tr("The system doesn't let CloudMus use the microphone.");
    if (error == u"in_background")
        return tr("Open CloudMus on this device to adjust: in the background it may not use the microphone.");
    if (error == u"not_heard")
        return tr("Not heard even at its loudest: %1. Turn it up there, on the device or on its speaker, or bring the "
                  "microphone closer, and adjust again.")
            .arg(named("speakers"));
    if (error == u"unsteady") {
        if (calibration.value("loud").toBool())
            return tr("Too loud for the microphone. Turn the speakers down or move the microphone away, and adjust "
                      "again.");
        if (noisy("speakers"))
            return tooNoisy("speakers");
        if (const auto uneven = named("uneven"); !uneven.isEmpty())
            return tr("The loudness of this one kept changing: %1. Keep quiet and adjust again, or set its volume by "
                      "hand.")
                .arg(uneven);
        return tr("The delay keeps changing: %1. Try again, or set the correction by hand.").arg(named("speakers"));
    }
    if (error == u"interrupted")
        return tr("Interrupted: nothing was changed.");
    return { };
}

QString RemoteControl::speakerName(const QString& id) const
{
    for (const auto& item : speakers_) {
        const auto speaker = item.toMap();
        if (speaker.value("id").toString() == id)
            return speaker.value("own").toBool() ? tr("This device") : speaker.value("emoji").toString();
    }
    return { };
}

void RemoteControl::updateSyncCheckHint()
{
    auto hint = describeSyncCheck();
    if (syncCheckHint_ == hint)
        return;
    syncCheckHint_ = std::move(hint);
    emit syncCheckHintChanged();
}

QString RemoteControl::describeSyncCheck() const
{
    if (!syncCheck())
        return { };
    const auto& status = api_.syncCheck();
    const auto error = status.value("error").toString();
    if (error == u"no_microphone")
        return tr("No microphone found.");
    if (error == u"in_background")
        return tr("Open CloudMus on the screen for a moment: only then may it start to use the microphone, and go on in the background.");
    if (!error.isEmpty())
        return tr("The system doesn't let CloudMus use the microphone.");
    const auto checkedAt = status.value("checkedAt").toDateTime();
    const auto time = QLocale().toString(checkedAt.time(), QLocale::ShortFormat);
    if (status.value("delayed").toBool()) {
        return checkedAt.isValid()
            ? tr("Not checked since %1: the sound keeps breaking off, or the tracks are too short.").arg(time)
            : tr("Can't check yet: the sound keeps breaking off, or the tracks are too short.");
    }
    if (!checkedAt.isValid())
        return tr("The first check comes in about a minute of music.");
    const auto found = status.value("speakers").toMap();
    // Without the player there's nothing to compare the others with.
    if (found.value(QString()).toMap().value("found") == QLatin1String("unheard"))
        return tr("Checked at %1: this device's own sound wasn't made out, so there was nothing to compare with.").arg(time);
    QStringList notes;
    for (auto iter = found.cbegin(); iter != found.cend(); ++iter) {
        const auto name = speakerName(iter.key());
        if (name.isEmpty())
            continue;
        const auto speaker = iter->toMap();
        const auto verdict = speaker.value("found").toString();
        if (verdict == u"corrected") {
            const double ms = speaker.value("correctedMs").toDouble();
            //: A speaker and by how much its delay was changed: "🐼 corrected by +3 ms"
            notes.append(tr("%1 corrected by %2 ms").arg(name, (ms > 0 ? QStringLiteral("+") : QStringLiteral("−")) + QString::number(qRound(std::abs(ms)))));
        } else if (verdict == u"doubtful") {
            notes.append(tr("%1 seems %2 ms off, to be checked again")
                             .arg(name, QString::number(qRound(std::abs(speaker.value("offMs").toDouble())))));
        } else if (verdict == u"silent") {
            notes.append(tr("%1 plays but isn't heard: see to that speaker").arg(name));
        } else if (verdict == u"unheard") {
            notes.append(tr("%1 wasn't made out").arg(name));
        } else if (verdict == u"broken") {
            notes.append(tr("%1 didn't play without a break").arg(name));
        }
    }
    if (notes.isEmpty())
        return tr("Checked at %1: in step.").arg(time);
    return tr("Checked at %1: %2.").arg(time, notes.join(QStringLiteral(" · ")));
}

void RemoteControl::setSpeakerFormat(QString format)
{
    if (!WebRemote::isSpeakerFormat(format) || speakerFormat() == format)
        return;
    core_.settings().setWebRemoteSpeakerFormat(format);
    api_.setSpeakerFormat(format);
    emit speakerFormatChanged();
}

void RemoteControl::setSpeakerPlace(QString id, QString place)
{
    if (id.isEmpty()) {
        if (!WebRemote::speakerPlace(place))
            return;
        core_.settings().setWebRemoteSpeakerPlace(place);
        api_.setOwnSpeakerPlace(place);
    } else {
        api_.setGuestSpeaker(id, { { "place", place } });
    }
}

void RemoteControl::setSpeakerOffset(QString id, double ms)
{
    if (!std::isfinite(ms))
        return;
    if (id.isEmpty()) {
        core_.settings().setWebRemoteSpeakerOffsetMs(ms);
        api_.setOwnSpeakerOffset(ms);
    } else {
        api_.setGuestSpeaker(id, { { "offsetMs", ms } });
    }
}

void RemoteControl::setSpeakerVolume(QString id, int percent)
{
    const int volume = qBound(0, percent, 100);
    if (id.isEmpty())
        api_.setOwnSpeakerTrim(volume);
    else
        api_.setGuestSpeaker(id, { { "volume", volume } });
}

void RemoteControl::setGuestIsSpeaker(QString id, bool on) { api_.setGuestIsSpeaker(id, on); }

void RemoteControl::testSpeaker(QString id) { api_.testSpeaker(id); }

QString RemoteControl::microphone() const { return core_.settings().webRemoteMicrophone(); }

void RemoteControl::setCalibrationCapture(std::unique_ptr<WebRemote::MicrophoneCapture> capture)
{
    api_.setCalibrationCapture(std::move(capture));
    refreshMicrophones();
}

void RemoteControl::refreshMicrophones()
{
    auto available = api_.microphones();
    if (available == microphones_)
        return;
    microphones_ = std::move(available);
    emit microphonesChanged();
}

void RemoteControl::setMicrophone(QString id)
{
    if (microphone() == id)
        return;
    core_.settings().setWebRemoteMicrophone(id);
    api_.setSyncCheckMicrophone(id);
    emit microphoneChanged();
}

bool RemoteControl::syncCheck() const { return core_.settings().webRemoteSyncCheck(); }

void RemoteControl::setSyncCheck(bool on)
{
    if (syncCheck() == on)
        return;
    core_.settings().setWebRemoteSyncCheck(on);
    api_.setSyncCheck(on);
    emit syncCheckChanged();
    updateSyncCheckHint();
}

void RemoteControl::startCalibration() { api_.startCalibration(microphone()); }
void RemoteControl::cancelCalibration() { api_.cancelCalibration(); }

void RemoteControl::setSpeakersAllowed(bool allowed)
{
    if (speakersAllowed() == allowed)
        return;
    core_.settings().setWebRemoteSpeakersAllowed(allowed);
    api_.setSpeakersAllowed(allowed);
    emit speakersAllowedChanged();
}

bool RemoteControl::running() const { return server_.isListening(); }
int RemoteControl::port() const { return server_.port(); }
int RemoteControl::clients() const { return api_.clients(); }
int RemoteControl::activityDisplaySeconds() const { return core_.settings().webRemoteActivitySeconds(); }

QVariantList RemoteControl::connectedGuests() const
{
    QVariantList result;
    const auto guests = api_.connectedGuests();
    result.reserve(guests.size());
    for (const WebRemote::GuestInfo& guest : guests) {
        result.append(QVariantMap {
            { QStringLiteral("id"), guest.id },
            { QStringLiteral("emoji"), guest.emoji },
            { QStringLiteral("address"), guest.peerIp },
        });
    }
    return result;
}

QVariantList RemoteControl::blockedGuests() const
{
    QVariantList result;
    const auto& blocked = api_.blockedGuests();
    result.reserve(blocked.size());
    for (const Config::BlockedRemoteGuest& guest : blocked) {
        result.append(QVariantMap {
            { QStringLiteral("id"), guest.id },
            { QStringLiteral("emoji"), guest.emoji },
            { QStringLiteral("address"), guest.peerIp },
        });
    }
    return result;
}

QString RemoteControl::shownLink() const { return links_.value(shownIndex_); }

void RemoteControl::setAddressProvider(std::function<QStringList()> provider)
{
    addressProvider_ = std::move(provider);
    refreshAddresses();
}

void RemoteControl::setVolumeControl(WebRemote::VolumeControl control) { api_.setVolumeControl(std::move(control)); }

void RemoteControl::systemVolumeChanged() { api_.volumeChanged(); }

void RemoteControl::setEnabled(bool on)
{
    const bool changed = enabled() != on;
    if (changed)
        core_.settings().setWebRemoteEnabled(on);
    if (on && !running())
        start();
    else if (changed && !on)
        stop();
    if (changed)
        emit enabledChanged();
}

void RemoteControl::setActivityDisplaySeconds(int seconds)
{
    const int clamped = qBound(WebRemote::kActivityDisplayMinSeconds, seconds, WebRemote::kActivityDisplayMaxSeconds);
    if (clamped == activityDisplaySeconds())
        return;
    core_.settings().setWebRemoteActivitySeconds(clamped);
    emit activityDisplaySecondsChanged();
    emit activityDisplayMsChanged();
}

void RemoteControl::start()
{
    auto& settings = core_.settings();
    if (settings.webRemoteKey().isEmpty())
        settings.setWebRemoteKey(WebRemote::newKey());
    api_.setKey(settings.webRemoteKey());
    const quint16 savedPort = settings.webRemotePort();
    if (!server_.listen(savedPort == 0 ? kDefaultPort : savedPort)) {
        setError(server_.errorString());
        return;
    }
    settings.setWebRemotePort(server_.port());
    setError({ });
    api_.stayAwake();
    refreshAddresses();
    emit portChanged();
    emit runningChanged();
}

void RemoteControl::stop()
{
    const bool wasRunning = running();
    api_.clearSpeakers();
    server_.close();
    updateLinks();
    setError({ });
    if (wasRunning) {
        emit portChanged();
        emit runningChanged();
    }
}

void RemoteControl::newCode()
{
    if (!enabled())
        return;
    const QString key = WebRemote::newKey();
    core_.settings().setWebRemoteKey(key);
    api_.setKey(key);
    server_.dropConnections();
    updateLinks();
}

void RemoteControl::showNextLink()
{
    if (links_.size() < 2)
        return;
    shownIndex_ = (shownIndex_ + 1) % links_.size();
    emit shownIndexChanged();
    emit shownLinkChanged();
}

void RemoteControl::refreshInterfaces()
{
    interfaces_ = WebRemote::interfaces();
    interfacesAge_.start();
}

void RemoteControl::refreshAddresses()
{
    if (running())
        refreshInterfaces();
    updateLinks();
}

void RemoteControl::disconnectGuest(const QString& clientId) { api_.disconnectGuest(clientId); }

void RemoteControl::blockGuest(const QString& clientId) { api_.blockGuest(clientId); }

void RemoteControl::unblockGuest(const QString& blockId) { api_.unblockGuest(blockId); }

void RemoteControl::updateLinks()
{
    const int oldIndex = shownIndex_;
    const QString oldLink = shownLink();
    const QString shownHost = hosts_.value(oldIndex);
    QStringList hosts;
    QStringList links;
    QStringList authorities;
    if (running()) {
        hosts = addressProvider_ ? addressProvider_() : WebRemote::rank(interfaces_);
        // Only addresses the IPv4 listener can actually serve belong in links and CSP.
        hosts.removeIf([](const QString& host) {
            return QHostAddress(host).protocol() != QAbstractSocket::IPv4Protocol
                || QHostAddress(host).toString() != host;
        });
        hosts.removeDuplicates();
        hosts = WebRemote::withWorkedFirst(std::move(hosts), core_.settings().webRemoteHost());
        const QString key = core_.settings().webRemoteKey();
        for (const QString& host : std::as_const(hosts)) {
            const QString authority = host + QLatin1Char(':') + QString::number(port());
            authorities.append(authority);
            links.append(QStringLiteral("http://") + authority + QStringLiteral("/#") + key);
        }
    }
    api_.setHosts(authorities);
    hosts_ = std::move(hosts);
    shownIndex_ = hosts_.indexOf(shownHost);
    if (shownIndex_ < 0 && !hosts_.isEmpty())
        shownIndex_ = 0;
    if (links_ != links) {
        links_ = std::move(links);
        emit linksChanged();
    }
    if (oldIndex != shownIndex_)
        emit shownIndexChanged();
    if (oldLink != shownLink())
        emit shownLinkChanged();
}

void RemoteControl::setError(const QString& error)
{
    if (error_ == error)
        return;
    error_ = error;
    emit errorChanged();
}

} // namespace ViewModel
