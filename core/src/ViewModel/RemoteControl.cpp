#include "RemoteControl.h"

#include <QCoreApplication>
#include <QVariantMap>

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
    connect(&api_, &WebRemote::Api::calibrationChanged, this, &RemoteControl::calibrationChanged);
    connect(&api_, &WebRemote::Api::calibrationRequested, this, &RemoteControl::startCalibration);
    connect(&core_.translator(), &I18n::Translator::languageChanged, this, &RemoteControl::speakerPlacesChanged);
    api_.setBlockedGuests(core_.settings().webRemoteBlockedGuests());
    connect(&api_, &WebRemote::Api::clientsChanged, this, &RemoteControl::clientsChanged);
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

void RemoteControl::updateSpeakers()
{
    auto speakers = api_.speakerMembers();
    if (speakers_ == speakers)
        return;
    speakers_ = std::move(speakers);
    emit speakersChanged();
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

void RemoteControl::stopSpeaker(QString id)
{
    if (!id.isEmpty())
        api_.stopSpeaker(id);
}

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
    emit microphoneChanged();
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
