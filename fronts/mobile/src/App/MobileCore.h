#pragma once

#include <QObject>
#include <QSettings>
#include <QStringList>
#include <QTimer>

#include "Core.h"
#include "DownloadsScreen.h"
#include "Feed.h"
#include "HighlightsScreen.h"
#include "ImitatedMusic.h"
#include "LibraryScreen.h"
#include "MainScreen.h"
#include "MediaTree.h"
#include "PlatformSettings.h"
#include "SignInHelperDownload.h"
#include "PlaylistScreens.h"
#include "PulseScreen.h"
#include "SearchScreen.h"
#include "SettingsScreen.h"
#include "SourceSettings.h"
#include "SourceSettingsScreen.h"
#include "TrackScreen.h"
#include "UpdateChecker.h"
#include "UpdateScreen.h"
#include "ViewSession.h"

namespace App {

// What the mobile front runs: the desktop's App::Core, plus the settings only
// a phone or a car has. Lives for the whole run of the process it's in: the
// playback service on Android, the app itself on the desktop.
class MobileCore : public QObject {
    Q_OBJECT

public:
    struct Paths {
        QString settingsFile;
        // See Rpc::SourceManager::setSpawnDelay() and
        // ViewModel::ActivePlaylist::setRefreshDelay(): for the phone and the
        // car, where a start has to be quick on little CPU.
        int spawnDelayMs = 0;
        int refreshDelayMs = 0;
        // The platform's media library (Rpc::SourceManager::setHostMedia),
        // if it has one.
        Rpc::HostMedia* hostMedia = nullptr;
        // Where an update of the app is downloaded to; none: this build
        // can't install one by itself (the release page instead).
        QString updatesDir;
        // How long after the last speaker has gone the volume all had together
        // goes back to full and the microphone is let go: a page opened anew
        // is back by then.
        int speakersGoneAfterMs = 10000;
    };

    explicit MobileCore(const Paths& paths, QObject* parent = nullptr);

    Core& core() { return core_; }
    ViewModel::NowPlaying& nowPlaying() { return core_.nowPlaying(); }
    ViewModel::ActivePlaylist& activePlaylist() { return core_.activePlaylist(); }
    ViewModel::TrackFilterModel& tracks() { return mainScreen_.rows(); }
    ViewModel::MainScreen& mainScreen() { return mainScreen_; }
    ViewModel::DownloadsScreen& downloadsScreen() { return downloadsScreen_; }
    ViewModel::PlatformSettings& settings() { return settings_; }
    ViewModel::LibraryScreen& library() { return library_; }
    // The first level's, the one the Library opens.
    ViewModel::PlaylistScreen& playlistScreen() { return playlistScreens_.at(0); }
    ViewModel::PlaylistScreens& playlistScreens() { return playlistScreens_; }
    ViewModel::SearchScreen& searchScreen() { return searchScreen_; }
    ViewModel::TrackScreen& trackScreen() { return trackScreen_; }
    ViewModel::MediaTree& mediaTree() { return mediaTree_; }
    ViewModel::SettingsScreen& settingsScreen() { return settingsScreen_; }
    ViewModel::SourceSettingsScreen& sourceSettingsScreen() { return sourceSettingsScreen_; }
    ViewModel::PulseScreen& pulseScreen() { return pulseScreen_; }
    ViewModel::UpdateScreen& updateScreen() { return updateScreen_; }
    ViewModel::HighlightsScreen& highlightsScreen() { return highlightsScreen_; }
    ViewModel::SignInHelperDownload& signInHelper() { return signInHelper_; }
    ViewModel::RemoteControl& remoteControl() { return core_.remoteControl(); }
    ViewModel::ViewSession& viewSession() { return viewSession_; }

    // A foreground service of Android's and its notification; an empty title
    // when it isn't needed.
    struct Notice {
        QString title;
        QString text;
        QString channelName;
        bool operator==(const Notice&) const = default;
    };
    // The sign-in on screen (LibraryScreen::watchSignIn) waiting for its code
    // to be confirmed elsewhere, in a browser, for the platform to keep the
    // process alive meanwhile (Android's SignInService).
    Notice signInNotice() const;
    // The speakers are kept in step by the microphone, for the platform to
    // let it listen with the screen off too (Android's MicrophoneService).
    Notice listeningNotice() const;

signals:
    void signInNoticeChanged();
    void listeningNoticeChanged();

private:
    // Developer tools' audio output and soft edges (PlatformSettings), kept
    // applied to the player.
    void applyPlaybackExperiments();
    void leaveUnstartedWhatAskedForSignIn();
    void updateSignInNotice();
    void updateListeningNotice();
    void giveBackVolumeWithoutSpeakers();
    void setUpUpdates(const QString& updatesDir);

    QSettings settingsStore_;
    // Sources that were signing in when the app was unloaded, to be shown
    // again when they come back up (leaveUnstartedWhatAskedForSignIn()).
    QStringList resumingSignIn_;
    Notice signInNotice_;
    Notice listeningNotice_;
    // Off the screen it couldn't be started again, so it outlives a guest that
    // is gone for a while.
    QTimer listeningEnds_;
    QTimer volumeBack_;
    Core core_;
    ViewModel::PlatformSettings settings_;
    ViewModel::LibraryScreen library_;
    ViewModel::MainScreen mainScreen_;
    ViewModel::DownloadsScreen downloadsScreen_;
    ViewModel::PlaylistScreens playlistScreens_;
    ViewModel::SearchScreen searchScreen_;
    ViewModel::TrackScreen trackScreen_;
    ViewModel::MediaTree mediaTree_;
    ViewModel::SourceSettings sourceSettings_;
    ViewModel::SettingsScreen settingsScreen_;
    ViewModel::SourceSettingsScreen sourceSettingsScreen_;
#ifdef Q_OS_ANDROID
    // Android's libmpv can't analyze the music (docs/plans/mpv.md): the views
    // move with music made up meanwhile.
    ViewModel::ImitatedMusic imitatedMusic_;
    ViewModel::AudioPulse imitatedPulse_;
#endif
    ViewModel::PulseScreen pulseScreen_;
    Update::UpdateChecker updates_;
    Highlights::Feed highlightsFeed_;
    ViewModel::UpdateScreen updateScreen_;
    ViewModel::HighlightsScreen highlightsScreen_;
    ViewModel::SignInHelperDownload signInHelper_;
    ViewModel::ViewSession viewSession_;
};

} // namespace App
