#pragma once

#include <QByteArray>
#include <QDate>
#include <QList>
#include <QSettings>
#include <QSize>
#include <QString>
#include <QStringList>

#include <optional>

#include "PlayMode.h"
#include "PowerSaver.h"

namespace Config {

// A named proxy from the user's list; sources pick one by `id` (see
// Settings::sourceConnection()).
struct ProxyConfig {
    enum class Type {
        Http,
        Socks5
    };

    // Stable across renames, so a source's choice survives them.
    QString id;
    QString name;
    Type type = Type::Http;
    QString host;
    int port = 0;
    QString username;
    QString password;

    bool operator==(const ProxyConfig&) const = default;
};

struct BlockedRemoteGuest {
    QString id;
    QString clientId;
    QString peerIp;
    QString emoji;

    bool operator==(const BlockedRemoteGuest&) const = default;
};

// QSettings-backed, cloudmus/fronts/qt/config.ini under Config::configHome().
class Settings {
public:
    explicit Settings(const QString& filePath = { });
    QString filePath() const { return settings_.fileName(); }

    QByteArray windowGeometry() const;
    void setWindowGeometry(const QByteArray& geometry);
    // The main window's unmaximized size, kept apart from windowGeometry():
    // the normal geometry in that blob can't be trusted on Wayland (see
    // Ui::MainWindow::normalSize_). Invalid when not saved yet.
    QSize windowNormalSize() const;
    void setWindowNormalSize(const QSize& size);

    QByteArray settingsDialogGeometry() const;
    void setSettingsDialogGeometry(const QByteArray& geometry);

    // The share of its splitter the sidebar / hero panel takes, in (0, 1) —
    // a fraction rather than pixels, so it comes back right at any window
    // size and the panes keep scaling with the window.
    double sidebarFraction() const;
    void setSidebarFraction(double fraction);

    double heroPanelFraction() const;
    void setHeroPanelFraction(double fraction);

    // The sidebar's collapsed rows, by ViewModel::SidebarModel::nodeKey() — every
    // other row starts expanded.
    QStringList sidebarCollapsed() const;
    void setSidebarCollapsed(const QStringList& keys);
    // What the sidebar last had selected (MainWindow::selectionKey()), to
    // open again at startup; empty for nothing.
    QString sidebarSelection() const;
    void setSidebarSelection(const QString& key);

    QString webRemoteSpeakerFormat() const;
    void setWebRemoteSpeakerFormat(const QString& name);
    QString webRemoteSpeakerPlace() const;
    void setWebRemoteSpeakerPlace(const QString& place);
    double webRemoteSpeakerOffsetMs() const;
    void setWebRemoteSpeakerOffsetMs(double ms);
    int webRemoteSpeakerTrim() const;
    void setWebRemoteSpeakerTrim(int percent);
    QString webRemoteMicrophone() const;
    void setWebRemoteMicrophone(const QString& id);
    bool webRemoteSyncCheck() const;
    void setWebRemoteSyncCheck(bool on);
    bool webRemoteSpeakersAllowed() const;
    void setWebRemoteSpeakersAllowed(bool allowed);
    bool webRemoteEnabled() const;
    void setWebRemoteEnabled(bool enabled);
    QString webRemoteKey() const;
    void setWebRemoteKey(const QString& key);
    quint16 webRemotePort() const;
    void setWebRemotePort(quint16 port);
    QString webRemoteHost() const;
    void setWebRemoteHost(const QString& host);
    QList<BlockedRemoteGuest> webRemoteBlockedGuests() const;
    void setWebRemoteBlockedGuests(const QList<BlockedRemoteGuest>& guests);
    int webRemoteActivitySeconds() const;
    void setWebRemoteActivitySeconds(int seconds);

    // Normal and quiet mode each keep their own level; `quiet` is which one
    // is in effect.
    int volume() const;
    void setVolume(int volume0To100);
    int quietVolume() const;
    void setQuietVolume(int volume0To100);
    bool quiet() const;
    void setQuiet(bool on);

    // The play modes as the user last set them (Playback::PlaybackController).
    bool shuffle() const;
    void setShuffle(bool on);
    Playback::RepeatMode repeatMode() const;
    void setRepeatMode(Playback::RepeatMode mode);

    // The playlist the main area last showed as active (see MainWindow's
    // ActiveContext) — restored on startup without starting playback.
    // `kind` is the Playlist.kind, or "history" for the History view.
    struct ActivePlaylistRef {
        QString sourceId;
        QString playlistId;
        QString kind;
    };
    ActivePlaylistRef lastActivePlaylist() const;
    void setLastActivePlaylist(const ActivePlaylistRef& ref);
    QString lastActiveTrackId() const;
    int lastActiveTrackIndex() const;
    void setLastActiveTrack(const QString& trackId, int index);
    // How far into that track: back to 0 for another track.
    qint64 lastActivePositionMs() const;
    void setLastActivePositionMs(qint64 positionMs);

    // Start playing the restored playlist at startup if it was playing
    // when the app last quit (ViewModel::ActivePlaylist). Off by default.
    bool resumePlaybackAtStartup() const;
    void setResumePlaybackAtStartup(bool on);
    // Whether playback was going, as the user left it — kept up to date
    // while it plays, so a logout or a kill counts too.
    bool wasPlaying() const;
    void setWasPlaying(bool playing);

    QString lastSourceId() const;
    void setLastSourceId(const QString& sourceId);

    // Glass (Theme::glassEnabled()) as the user chose it, or nullopt if
    // they never did — Theme::glassByDefault() decides then. It's still
    // only on where the window system can blur (Integration::WindowGlass).
    // Read once at startup.
    std::optional<bool> glassBackground() const;
    void setGlassBackground(bool on);

    // Light or dark look, or System: whatever the desktop's scheme is.
    enum class ColorScheme {
        System,
        Light,
        Dark
    };
    // The language of the front's texts, a code from I18n::supportedLanguages();
    // empty follows the system.
    QString language() const;
    void setLanguage(const QString& code);

    ColorScheme colorScheme() const;
    void setColorScheme(ColorScheme scheme);

    // The color of the panel the tray icon sits on, when the user says what
    // the desktop doesn't — Auto follows the scheme, as the glyph's pick
    // always has. A dark panel under light apps is not rare.
    enum class TrayPanel {
        Auto,
        Light,
        Dark
    };
    TrayPanel trayPanel() const;
    void setTrayPanel(TrayPanel panel);

    Power::PowerSaver::Mode powerSaverMode() const;
    void setPowerSaverMode(Power::PowerSaver::Mode mode);
    int ambientFps() const;
    void setAmbientFps(int fps);

    // A system notification on every track change. Off by default on
    // Windows, where each one also piles up in the Action Center.
    bool trackNotifications() const;
    void setTrackNotifications(bool on);

    // Snow on the playing cover over the New Year (Holiday::Snow).
    bool holidayMood() const;
    void setHolidayMood(bool on);

    // One hotkey as the user set it (Hotkeys::actions() names them by id).
    // `key` is a QKeySequence in portable text, empty for none.
    struct HotkeyConfig {
        QString key;
        // Works with the window out of focus (where the desktop allows it),
        // not just inside the app.
        bool global = true;
        // Says what the action did in a notification (for the actions that can).
        bool notify = true;
        // Plays a sound saying what it did (for the actions that can).
        bool sound = true;

        bool operator==(const HotkeyConfig&) const = default;
    };
    // nullopt until the user changed it: the action's defaults apply.
    std::optional<HotkeyConfig> hotkey(const QString& id) const;
    void setHotkey(const QString& id, const HotkeyConfig& config);
    void resetHotkey(const QString& id);

    bool closeMinimizesToTray() const;
    void setCloseMinimizesToTray(bool value);

    // macOS: a click on the menu bar icon shows the window, a right-click
    // opens the menu (Integration::TrayIcon::setClickShowsWindow()). Off:
    // any click opens the menu, macOS's own way. Elsewhere a click always
    // shows the window.
    bool trayClickShowsWindow() const;
    void setTrayClickShowsWindow(bool value);

    // macOS: the Dock icon shows the playing track's cover
    // (Integration::DockTile::setShowsCover()). Off: the logo.
    bool dockShowsCover() const;
    void setDockShowsCover(bool value);

    // Launched at login (Integration::Autostart): stay in the tray instead
    // of opening the window.
    bool startHiddenAtLogin() const;
    void setStartHiddenAtLogin(bool value);

    // The user's proxies, in their order. Stored with passwords in the
    // clear, which is why the config file is kept private to the user
    // (see the constructor).
    QList<ProxyConfig> proxies() const;
    void setProxies(const QList<ProxyConfig>& proxies);

    // How a source connects: kSystemConnection (inherit the environment's
    // proxy settings, if any — the default), kDirectConnection, or a
    // ProxyConfig::id.
    static constexpr auto kSystemConnection = "system";
    static constexpr auto kDirectConnection = "direct";
    QString sourceConnection(const QString& sourceId) const;
    // How many of a source's lately played tracks its radio keeps from
    // coming again (see ActivePlaylist::startRadio()). 0: any may.
    // No more than History holds.
    static constexpr int kDefaultRadioRepeatGap = 30;
    static constexpr int kMaxRadioRepeatGap = 500;
    int sourceRadioRepeatGap(const QString& sourceId) const;
    void setSourceRadioRepeatGap(const QString& sourceId, int tracks);
    // ...and for how many days since they played, whichever keeps a track
    // away longer. 0 (the default): by the count alone. History holds 500
    // of a source's tracks, so this reaches no further back than that.
    static constexpr int kMaxRadioRepeatDays = 30;
    int sourceRadioRepeatDays(const QString& sourceId) const;
    void setSourceRadioRepeatDays(const QString& sourceId, int days);
    // How many connections a source's track is downloaded over at once.
    // 0 (the default): as many as the source suggests for the stream
    // (StreamDescriptor::maxConnections), else one.
    // Qt's network access manager opens no more than six to a host.
    static constexpr int kMaxDownloadConnections = 6;
    int sourceDownloadConnections(const QString& sourceId) const;
    void setSourceDownloadConnections(const QString& sourceId, int connections);
    // How many seconds a source's track may take to start playing — its
    // stream resolved, and the first of it played — before it is tried again
    // (Playback::PlaybackController::setStartTimeoutProvider()). A slow
    // connection wants more.
    static constexpr int kDefaultStartTimeout = 20;
    static constexpr int kMinStartTimeout = 5;
    static constexpr int kMaxStartTimeout = 120;
    int sourceStartTimeout(const QString& sourceId) const;
    void setSourceStartTimeout(const QString& sourceId, int seconds);
    void setSourceConnection(const QString& sourceId, const QString& connection);

    // Backend manifest ids the user switched off (Rpc::SourceManager).
    QStringList disabledSources() const;
    void setDisabledSources(const QStringList& ids);
    QStringList disabledSearchSources() const;
    void setDisabledSearchSources(const QStringList& ids);

    // The playlist ids the user put at a source's top level in the sidebar,
    // in order — nullopt until they first change it, when the source's own
    // Playlist.featured suggestion applies instead (ViewModel::SidebarModel).
    std::optional<QStringList> favorites(const QString& sourceId) const;
    void setFavorites(const QString& sourceId, const QStringList& playlistIds);
    // Whether the user was told, once, where a station taken out of the
    // favorites went (MainWindow::toggleFavorite()).
    bool hiddenFavoriteHintShown() const;
    void setHiddenFavoriteHintShown();

    // The GitHub star prompt (App::StarPrompt): how many distinct days the
    // player was used on, the last of them, and whether it was shown.
    int starPromptUsageDays() const;
    QDate starPromptLastUsageDay() const;
    void setStarPromptUsage(int days, QDate lastDay);
    bool starPromptDone() const;
    void setStarPromptDone();

    // Whether the introduction's slides were seen (App::Introduction);
    // nullopt until a launch that knows of them.
    std::optional<bool> introductionSeen() const;
    void setIntroductionSeen(bool seen);

    // Subfolders of the download folder a track is saved into — see
    // Library::downloadDirectoryFor().
    enum class DownloadLayout {
        Flat,
        BySource, // <source name>/
        ByArtist, // <artist>/
        ByArtistAlbum, // <artist>/<album>/
    };
    DownloadLayout downloadLayout() const;
    void setDownloadLayout(DownloadLayout layout);

    static QString defaultDownloadDirectory();
    QString downloadDirectory() const;
    // An empty path or the default one resets to the default.
    void setDownloadDirectory(const QString& path);
    // Whether saving tracks is on at all — off until the user turns it on
    // (and agrees to what downloads are for, see Ui::Settings::DownloadsPage).
    bool downloadsEnabled() const;
    void setDownloadsEnabled(bool on);

    // Preloading (Playback::Preloader): how many tracks past the playing
    // one are downloaded ahead — of a playlist, and of a radio — and how
    // much disk the downloaded tracks may take, in megabytes.
    static constexpr int kMaxPreloadTracks = 50;
    int preloadPlaylistTracks() const;
    void setPreloadPlaylistTracks(int tracks);
    int preloadRadioTracks() const;
    void setPreloadRadioTracks(int tracks);
    int preloadCacheMaxMb() const;
    void setPreloadCacheMaxMb(int megabytes);
    // Caching (ViewModel::Caching): how much disk the covers' caches may
    // take, in megabytes, and how much memory their pictures. Defaults are
    // Covers::CoverArtCache's own, so the two can't drift apart.
    int coversDiskMaxMb() const;
    void setCoversDiskMaxMb(int megabytes);
    int coversMemoryMb() const;
    void setCoversMemoryMb(int megabytes);
    // How much of the disk is kept free, in megabytes (Playback::DiskSpace):
    // caches give way before it, downloads stop at it.
    int diskReserveMb() const;
    void setDiskReserveMb(int megabytes);

    // The update the user declined (Update::UpdateChecker): not offered
    // again at startup — a newer one is.
    QString skippedUpdateVersion() const;
    void setSkippedUpdateVersion(const QString& version);

    // The newest release whose highlights the user has seen (or that was
    // running on a new install), empty at first. Saved
    // through Highlights::rememberSeen(), which never goes back.
    QString highlightsSeenVersion() const;
    void setHighlightsSeenVersion(const QString& version);

    bool analyticsEnabled() const;
    void setAnalyticsEnabled(bool on);

    // Crash reports go to Sentry (see Diagnostics::CrashReporter). Applied
    // at the next start.
    bool crashReportsEnabled() const;
    void setCrashReportsEnabled(bool on);
    // The same, read straight from the config file: the crash reporter starts
    // before Core (and so Settings) exists.
    static bool crashReportsEnabledOnDisk();

    // Random installation identifier, kept when analytics is switched off.
    QString analyticsClientId();
    // Numbers this run's analytics session: 1 for the installation's first.
    int nextAnalyticsSession();

private:
    void restrictPermissions();

    QSettings settings_;
};

} // namespace Config
