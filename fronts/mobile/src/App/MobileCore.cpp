#include "MobileCore.h"

#include <QDateTime>
#include <QDir>
#include <QUrl>

#include <chrono>
#include <utility>

#include "PlaybackController.h"
#include "ProxyRouting.h"
#include "SidebarModel.h"
#include "SourceManager.h"
#include "Sources.h"

namespace App {

namespace {
constexpr std::chrono::minutes kListeningOutlivesGuests { 10 };
} // namespace

MobileCore::MobileCore(const Paths& paths, QObject* parent)
    : QObject(parent)
    , settingsStore_(paths.settingsFile, QSettings::IniFormat)
    , settings_(settingsStore_)
    , library_(core_.sources(), core_.activePlaylist(), core_.nowPlaying(), core_.authStates(), core_.sourcePage(),
          core_.sourceManager(), core_.coverArtCache(), core_.settings())
    , mainScreen_(core_)
    , downloadsScreen_(core_)
    , playlistScreens_(core_)
    , searchScreen_(core_)
    , trackScreen_(core_, mainScreen_, playlistScreens_)
    , mediaTree_(core_.sources(), core_.sourceManager(), library_, core_.coverArtCache(), core_.playback())
    , sourceSettings_(core_.sourceManager(), core_.settings())
    , settingsScreen_(core_, sourceSettings_)
    , sourceSettingsScreen_(core_, sourceSettings_)
#ifdef Q_OS_ANDROID
    , imitatedMusic_([this]() { return core_.playback().isPlaying(); })
    , imitatedPulse_(imitatedMusic_.source())
    , pulseScreen_(imitatedPulse_, core_.logoSound())
#else
    , pulseScreen_(core_.audioPulse(), core_.logoSound())
#endif
    , updates_(core_.settings())
    , highlightsFeed_(*updates_.network(), Intro::Device::Phone, Highlights::Feed::defaultCacheDir())
    , updateScreen_(updates_)
    , highlightsScreen_(highlightsFeed_, updates_, core_.settings())
    , signInHelper_(updates_)
    , viewSession_(core_)
{
    library_.setPlaylistScreens(playlistScreens_);
    searchScreen_.setPlaylistScreens(playlistScreens_);
    core_.messages().setOfflineShownElsewhere(true); // mainScreen_.offline()
    core_.activePlaylist().setRefreshDelay(paths.refreshDelayMs);
    core_.sourceManager().setSpawnDelay(paths.spawnDelayMs);
    leaveUnstartedWhatAskedForSignIn();
    listeningEnds_.setSingleShot(true);
    listeningEnds_.setInterval(kListeningOutlivesGuests);
    connect(&listeningEnds_, &QTimer::timeout, this, [this] {
        listeningNotice_ = { };
        emit listeningNoticeChanged();
    });
    for (const auto changed : { &ViewModel::RemoteControl::enabledChanged, &ViewModel::RemoteControl::speakersAllowedChanged,
             &ViewModel::RemoteControl::speakersChanged, &ViewModel::RemoteControl::syncCheckChanged })
        connect(&remoteControl(), changed, this, &MobileCore::updateListeningNotice);
    connect(&core_.translator(), &I18n::Translator::languageChanged, this, &MobileCore::updateListeningNotice);
    volumeBack_.setSingleShot(true);
    volumeBack_.setInterval(paths.volumeBackAfterMs);
    connect(&volumeBack_, &QTimer::timeout, this, &MobileCore::giveBackVolumeWithoutSpeakers);
    connect(&remoteControl(), &ViewModel::RemoteControl::speakersChanged, this, [this] {
        if (remoteControl().speakers().size() > 1)
            volumeBack_.stop();
        else if (!volumeBack_.isActive())
            volumeBack_.start();
    });
    volumeBack_.start(); // the app may have been closed with it low
    applyPlaybackExperiments();
    // As the desktop's main() does: the streams go through a local relay.
    Net::bypassProxyForLoopback();
    core_.sourceManager().setHostMedia(paths.hostMedia);
    core_.sourceManager().startAll();
    setUpUpdates(paths.updatesDir);
}

void MobileCore::setUpUpdates(const QString& updatesDir)
{
    // As the desktop's --update-from and --update-feed: to try an update
    // with a feed of one's own (on Android, PlaybackService sets them from
    // update-feed.txt in the app's external files).
    const QString from = qEnvironmentVariable("CLOUDMUS_UPDATE_FROM");
    const QUrl testFeed(qEnvironmentVariable("CLOUDMUS_UPDATE_FEED"));
    const QUrl testHighlightsFeed(qEnvironmentVariable("CLOUDMUS_HIGHLIGHTS_FEED"));
    const QString version = from.isEmpty() ? QStringLiteral(CLOUDMUS_MOBILE_VERSION) : from;
    highlightsFeed_.setVersion(version);
    if (testHighlightsFeed.isValid() && !testHighlightsFeed.isEmpty())
        highlightsFeed_.setUrl(testHighlightsFeed);
    updateScreen_.setHighlights(&highlightsFeed_, core_.settings(), &core_.translator());
    highlightsScreen_.setTranslator(&core_.translator());
    highlightsScreen_.setCheckDevBuildsProvider([this] { return updateScreen_.checkDevBuilds(); });
    connect(
        &highlightsScreen_, &ViewModel::HighlightsScreen::stepTaken, &core_.analytics(), &Analytics::recordHighlights);
    connect(&updateScreen_, &ViewModel::UpdateScreen::stepTaken, &core_.analytics(),
        [this](const QString& step) { core_.analytics().recordUpdate(step); });
    connect(&updateScreen_, &ViewModel::UpdateScreen::offered, &core_.analytics(),
        [this](bool manual) { core_.analytics().recordUpdate(QStringLiteral("offered"), manual); });
    // Developer tools' update server, if any (PlatformSettings::updateServer).
    auto configure = [this, version, testFeed] {
        QUrl feed = testFeed;
        const QString server = settings_.updateServer();
        if (feed.isEmpty() && !server.isEmpty()) {
            feed = QUrl::fromUserInput(
                server.contains(QLatin1String("://")) ? server : QStringLiteral("http://") + server);
            if (!feed.path().endsWith(QLatin1String(".json")))
                feed.setPath(QStringLiteral("/releases.json"));
        }
        if (feed.isValid() && !feed.isEmpty())
            updates_.configure(version, feed);
        else
            updates_.configure(version);
        // A test of an update is with builds between tags: checked at start too.
        updateScreen_.setCheckDevBuilds(!feed.isEmpty());
    };
    configure();
    connect(&settings_, &ViewModel::PlatformSettings::updateServerChanged, this, configure);
    if (updatesDir.isEmpty()) {
        updateScreen_.setInstallUnavailable(QString());
        return;
    }
    // What's left there is an update installed since, or one given up on.
    QDir dir(updatesDir);
    dir.removeRecursively();
    dir.mkpath(QStringLiteral("."));
    updateScreen_.setDownloadPath(
        [updatesDir](const Update::Release& release) { return updatesDir + QLatin1Char('/') + release.assetName; });
    signInHelper_.setDirectory(updatesDir);
}

void MobileCore::applyPlaybackExperiments()
{
    Playback::PlaybackController& playback = core_.playback();
    auto applyOutput = [this, &playback] {
        // The other one stays behind it, for a device where this one fails.
        const QByteArray output
            = settings_.audioOutput() == QLatin1String("audiotrack") ? "audiotrack,opensles" : "opensles,audiotrack";
        playback.setOutput(output, settings_.outputChunkFrames());
    };
    auto applyEdges = [this, &playback] { playback.setEdges(settings_.fadeMs(), settings_.fadeSettleMs()); };
#ifdef Q_OS_ANDROID
    // The desktop's outputs have no such options: there it plays as the
    // desktop front does.
    applyOutput();
    connect(&settings_, &ViewModel::PlatformSettings::audioOutputChanged, this, applyOutput);
    connect(&settings_, &ViewModel::PlatformSettings::outputChunkFramesChanged, this, applyOutput);
#else
    Q_UNUSED(applyOutput)
#endif
    applyEdges();
    connect(&settings_, &ViewModel::PlatformSettings::fadeMsChanged, this, applyEdges);
    connect(&settings_, &ViewModel::PlatformSettings::fadeSettleMsChanged, this, applyEdges);
}

void MobileCore::leaveUnstartedWhatAskedForSignIn()
{
    // Each costs a Python and its memory just to say it wants a sign-in. It's
    // only known by having asked last time, so a source runs once to tell, then
    // waits until it's opened in the Library (ViewModel::LibraryScreen). Only
    // for asking: an error is no sign of a source that's not in use.
    const QString key = QStringLiteral("unstartedSources");
    // Until when the code a source showed is good. Following the link to
    // confirm it opens a browser, and a phone short of memory unloads the
    // whole app meanwhile: coming back, the source starts at once to go on
    // with that code (the backend keeps it), so it signs in by itself
    // instead of waiting to be opened and asking for a new one.
    const QString pendingGroup = QStringLiteral("signInPendingUntil");
    const QDateTime now = QDateTime::currentDateTimeUtc();
    QStringList unstarted = settingsStore_.value(key).toStringList();
    settingsStore_.beginGroup(pendingGroup);
    for (const QString& sourceId : settingsStore_.childKeys()) {
        if (settingsStore_.value(sourceId).toDateTime() > now) {
            unstarted.removeAll(sourceId);
            resumingSignIn_.append(sourceId);
        } else
            settingsStore_.remove(sourceId);
    }
    settingsStore_.endGroup();
    core_.sourceManager().setDeferredIds(unstarted);
    connect(&library_, &ViewModel::LibraryScreen::watchedSignInChanged, this, &MobileCore::updateSignInNotice);
    Rpc::AuthStates& states = core_.authStates();
    for (const QString& sourceId : unstarted)
        states.setSignedOut(sourceId); // it's what the Library shows for it
    connect(&states, &Rpc::AuthStates::changed, this, [this, key, pendingGroup, &states](const QString& sourceId) {
        const Rpc::AuthStates::State state = states.state(sourceId);
        const QString pendingKey = pendingGroup + QLatin1Char('/') + sourceId;
        const std::optional<AuthMethod> code = state.method({ QStringLiteral("code") });
        const int expiresInSec = code ? code->expiresInSec.value_or(0) : 0;
        if (expiresInSec > 0)
            settingsStore_.setValue(pendingKey, QDateTime::currentDateTimeUtc().addSecs(expiresInSec));
        else
            settingsStore_.remove(pendingKey);
        // Back where it was left: the Library on the source signing in, not
        // on the first one. Once it's up and has its code again.
        if (!state.methods.isEmpty() && resumingSignIn_.removeAll(sourceId) > 0)
            library_.selectSource(sourceId);
        updateSignInNotice();
        QStringList list = settingsStore_.value(key).toStringList();
        const bool wanted = state.hasProblem && state.errorMessage.isEmpty();
        if (wanted == list.contains(sourceId))
            return;
        if (wanted)
            list.append(sourceId);
        else
            list.removeAll(sourceId);
        settingsStore_.setValue(key, list);
    });
}

MobileCore::Notice MobileCore::signInNotice() const { return signInNotice_; }

void MobileCore::updateSignInNotice()
{
    Notice notice;
    const Rpc::AuthStates& states = core_.authStates();
    const ViewModel::SidebarModel& model = core_.sources().model();
    // Only for the sign-in on screen (the app may be behind a browser then):
    // a code left behind is no reason to stay loaded.
    const QString sourceId = library_.watchedSignIn();
    if (!sourceId.isEmpty() && states.state(sourceId).method({ QStringLiteral("code") })) {
        notice.title = tr("Signing in to %1").arg(model.sourceName(sourceId));
        notice.text = tr("Waiting for the code %1 to be confirmed")
                          .arg(*states.state(sourceId).method({ QStringLiteral("code") })->code);
        notice.channelName = tr("Sign-in");
    }
    if (notice == signInNotice_)
        return;
    signInNotice_ = notice;
    emit signInNoticeChanged();
}

MobileCore::Notice MobileCore::listeningNotice() const { return listeningNotice_; }

void MobileCore::updateListeningNotice()
{
    const auto& remote = remoteControl();
    const bool on = remote.enabled() && remote.speakersAllowed() && remote.syncCheck();
    if (on && remote.speakers().size() > 1)
        listeningEnds_.stop();
    else if (on && !listeningNotice_.title.isEmpty()) {
        if (!listeningEnds_.isActive())
            listeningEnds_.start();
    } else {
        listeningEnds_.stop();
        if (!std::exchange(listeningNotice_, { }).title.isEmpty())
            emit listeningNoticeChanged();
        return;
    }
    const Notice notice { tr("Keeping the speakers in step"), tr("Once a minute the microphone listens to them"),
        tr("Microphone") };
    if (notice == listeningNotice_)
        return;
    listeningNotice_ = notice;
    emit listeningNoticeChanged();
}

// The player's own volume is there for all the speakers together: without them
// nothing in the app shows it, and a phone would stay quiet for no reason to be
// seen. Not where it's the only volume there is, as on a head unit.
void MobileCore::giveBackVolumeWithoutSpeakers()
{
    if (remoteControl().speakers().size() <= 1 && remoteControl().hasSystemVolume() && !nowPlaying().quiet())
        nowPlaying().glideToVolume(100);
}

} // namespace App
