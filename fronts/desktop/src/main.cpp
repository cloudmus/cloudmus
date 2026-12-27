#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QIcon>
#include <QMenu>
#include <QSize>
#include <QStandardPaths>
#include <QStyleFactory>
#include <QSystemTrayIcon>
#include <QTimer>

#include <functional>
#include <memory>

#include "AppIdentity.h"
#include "AppShortcuts.h"
#include "AudioPulse.h"
#include "Autostart.h"
#include "DesktopCore.h"
#include "PlatformBrowser.h"
#include "Coro.h"
#include "CoverArtCache.h"
#include "CrashReporter.h"
#include "CrashShortcut.h"
#include "FocusRing.h"
#include "Fonts.h"
#include "FrameClock.h"
#include "GA4Config.h"
#include "GeneratedCoverArt.h"
#include "GlobalHotkeys.h"
#include "HoldToQuit.h"
#include "Logging.h"
#include "MainWindow.h"
#include "NotificationToast.h"
#include "Paths.h"
#include "PlaybackController.h"
#include "PowerSaver.h"
#include "ProxyRouting.h"
#include "RpcClient.h"
#include "SentryConfig.h"
#include "Settings.h"
#include "Settings/InterfacePage.h"
#include "Settings/StartupPage.h"
#include "SingleInstance.h"
#include "SourceManager.h"
#include "StarPromptFlow.h"
#include "Style.h"
#include "StyleSheet.h"
#include "SystemPowerSaver.h"
#include "ThemedToolTip.h"
#include "Tokens.h"
#include "TrayIcon.h"
#include "Typography.h"
#include "UpdateFlow.h"
#include "Version.h"
#include "WindowGlass.h"
#include "WindowHost.h"

#ifdef Q_OS_WIN
#include <windows.h>

#include <shobjidl.h>

#include "FirstFrameBackground.h"
#include "SmtcService.h"
#include "TaskbarThumbButtons.h"
#else
#include "QuitSignals.h"

#include <csignal>
#endif
#ifdef Q_OS_LINUX
#include "MprisService.h"
#endif
#ifdef Q_OS_MACOS
#include "DockIcon.h"
#include "DockTile.h"
#include "NowPlayingCenter.h"
#include "QuitKeyMac.h"
#endif

namespace {

// Awaits every backend's shutdown() in turn (closeStdin -> terminate ->
// kill fallback, per docs/protocol.md §4.2) before calling done, so
// quitting never leaves an orphan backend subprocess behind.
Rpc::Task<void> shutdownAll(Rpc::SourceManager& sourceManager, std::function<void()> done)
{
    const QList<Rpc::RpcClient*> clients = sourceManager.clients();
    for (Rpc::RpcClient* client : clients) {
        try {
            co_await client->shutdown();
        } catch (const Rpc::RpcCallException&) {
            // best-effort — RpcClient::shutdown() already falls back to
            // terminate/kill regardless of whether the ack arrived.
        }
    }
    done();
}

// What this process was started with, for the running instance to act on.
App::SingleInstance::Launch currentLaunch(const QApplication& app)
{
    App::SingleInstance::Launch launch;
    launch.arguments = app.arguments().mid(1);
    launch.workingDirectory = QDir::currentPath();
    // Wayland launchers hand over XDG_ACTIVATION_TOKEN, X11 ones
    // DESKTOP_STARTUP_ID.
    launch.activationToken = qEnvironmentVariable("XDG_ACTIVATION_TOKEN", qEnvironmentVariable("DESKTOP_STARTUP_ID"));
    return launch;
}

#ifdef Q_OS_WIN
// Windows' "Smooth edges of screen fonts" and ClearType settings.
enum class FontSmoothing {
    Off,
    Grayscale,
    ClearTypeRgb,
    ClearTypeBgr,
};

FontSmoothing systemFontSmoothing()
{
    BOOL enabled = TRUE;
    SystemParametersInfoW(SPI_GETFONTSMOOTHING, 0, &enabled, 0);
    if (!enabled)
        return FontSmoothing::Off;
    UINT type = 0;
    if (!SystemParametersInfoW(SPI_GETFONTSMOOTHINGTYPE, 0, &type, 0) || type != FE_FONTSMOOTHINGCLEARTYPE)
        return FontSmoothing::Grayscale;
    UINT orientation = FE_FONTSMOOTHINGORIENTATIONRGB;
    SystemParametersInfoW(SPI_GETFONTSMOOTHINGORIENTATION, 0, &orientation, 0);
    return orientation == FE_FONTSMOOTHINGORIENTATIONBGR ? FontSmoothing::ClearTypeBgr : FontSmoothing::ClearTypeRgb;
}
#endif

} // namespace

int main(int argc, char** argv)
{
    // Before libmpv or any network access reads the environment.
    Net::bypassProxyForLoopback();
#ifdef Q_OS_WIN
    // Before any window exists (Microsoft's own guidance) — ties this
    // process's windows, and Integration::SmtcService's session, to one
    // stable identity, so Explorer can resolve an icon/name for them.
    // Hardware media keys and the lock screen worked without this
    // (SmtcService::pushThumbnail() feeds them the cover directly), but
    // the volume flyout's "Now playing" card (Windows 10) stayed blank —
    // that one specifically needs to resolve the running process back to
    // a registered app. Its name there also needs the Start Menu shortcut
    // to carry this id (AppIdentity::registerAppUserModelId()).
    SetCurrentProcessExplicitAppUserModelID(Integration::AppIdentity::kAppUserModelId);
    // FreeType, not Qt's default DirectWrite: at fractional display scales
    // (13px at 125%) DirectWrite's text came out jagged, with uneven stems.
    // FreeType renders the bundled Manrope as on Linux. Left alone if set,
    // so it can still be overridden.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "windows:fontengine=freetype");
    // Qt's FreeType engine doesn't read the system's ClearType setting: it
    // takes the subpixel layout from this variable, else from a registry
    // key only the ClearType tuner writes — so text was grayscale even
    // with ClearType on. Read once; a change applies after a restart.
    const FontSmoothing fontSmoothing = systemFontSmoothing();
    if (qEnvironmentVariableIsEmpty("QT_SUBPIXEL_AA_TYPE")) {
        if (fontSmoothing == FontSmoothing::ClearTypeRgb)
            qputenv("QT_SUBPIXEL_AA_TYPE", "RGB");
        else if (fontSmoothing == FontSmoothing::ClearTypeBgr)
            qputenv("QT_SUBPIXEL_AA_TYPE", "BGR");
    }
#endif
    muteFontWarnings();
    QApplication app(argc, argv);
#ifdef Q_OS_MACOS
    // Qt's Cocoa plugin turns menu icons off, as native macOS menus go
    // without them. Ours are the app's own, not the system's, and their
    // icons carry state — whether a track is liked shows only there.
    // After the QApplication: the plugin sets its default while it's made.
    QCoreApplication::setAttribute(Qt::AA_DontShowIconsInMenus, false);
#endif
    // Animations at the monitor's refresh rate instead of Qt's fixed 60 FPS.
    Ui::DisplayAnimationDriver animationDriver;
    animationDriver.install();
    // Fusion, not whatever native style the desktop provides (Breeze under
    // KDE): Breeze's own QCommonStyle-derived painting largely ignores QSS
    // properties like border-radius on QPushButton/QToolButton, which is
    // why the design system's round Icon/Play buttons rendered as plain
    // squares under it — Fusion is Qt's own style and fully respects the
    // stylesheet Theme::StyleSheet generates. Wrapped in CloudMusStyle for
    // the one thing QSS alone can't do: genuinely rounding QMenu (see
    // Style.h) — every other widget still renders exactly as plain Fusion
    // would.
    QApplication::setStyle(new Theme::CloudMusStyle(QStyleFactory::create(QStringLiteral("Fusion"))));
    QApplication::setOrganizationName(QStringLiteral("cloudmus"));
    QApplication::setApplicationName(QStringLiteral("cloudmus-qt"));
    QApplication::setApplicationVersion(QStringLiteral(CLOUDMUS_VERSION));
    // Must match the "cloudmus-qt.desktop" basename AppRun installs to
    // ~/.local/share/applications/ (see packaging/appimage/apprun) — without a
    // consistent app_id tying the two together, Wayland compositors that
    // can't take a window icon directly from the client (the bundled Qt6
    // in the AppImage predates the xdg-toplevel-icon-v1 protocol) have no
    // way to resolve one from a .desktop file's Icon= key at all.
    QApplication::setDesktopFileName(QStringLiteral("cloudmus-qt"));
    // Before anything touches the shared state — debug.log, the crash
    // reports, analytics: a second launch only hands over to the running
    // instance (raising its window) and exits.
    App::SingleInstance singleInstance;
    if (!singleInstance.claim(currentLaunch(app)))
        return 0;
    // The macOS move must finish before legacy logs and crashes are moved
    // out of the config directory and before settings or backends open it.
    Config::migrateMacStorage();
    Config::migrateLegacyState();
    installLogging(); // reads --debug / CLOUDMUS_QT_DEBUG — see Logging.h
    // Next to debug.log. Right after logging, so the report of even an
    // early crash carries the log lines before it.
    // Why Sentry is off, if it is: the one thing a tester can't see otherwise.
    const bool crashReportsOn = Config::Settings::crashReportsEnabledOnDisk();
    if (QStringLiteral(CLOUDMUS_SENTRY_DSN).isEmpty())
        qInfo() << "cloudmus-qt: this build has no Sentry DSN, crashes stay local";
    else if (!crashReportsOn)
        qInfo() << "cloudmus-qt: crash reports are switched off in Settings";
    Diagnostics::CrashReporter::install({
        Config::stateDir() + QStringLiteral("/crashes"),
        QStringLiteral(CLOUDMUS_VERSION),
        // Read from the file: Settings doesn't exist yet. The setting
        // applies from the next start.
        crashReportsOn ? QStringLiteral(CLOUDMUS_SENTRY_DSN) : QString(),
        debugLoggingRequested(),
    });
    // The AppImage's AppRun reports an app that dies before this point (the
    // linker, Qt's platform plugin) and learns it got this far from the marker
    // file going away; from here the crash reporter is responsible. Not
    // inherited by the backends.
    if (const QString marker = qEnvironmentVariable("CLOUDMUS_STARTUP_MARKER"); !marker.isEmpty()) {
        QFile::remove(marker);
        qunsetenv("CLOUDMUS_STARTUP_MARKER");
    }
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &Diagnostics::CrashReporter::shutdown);
    // Ctrl+Shift+Alt+F12 five times in three seconds: crashes on purpose, to try a build's
    // crash reporting.
    Diagnostics::CrashShortcut crashShortcut;
    app.installEventFilter(&crashShortcut);
    const QStringList crashReports = Diagnostics::CrashReporter::takeNewReports();
    for (const QString& report : crashReports)
        qWarning() << "cloudmus-qt: the last run crashed, report:" << report;
    // Must happen before anything builds a Theme::Typography::font(): Qt
    // resolves/caches a family's available faces the first time a QFont
    // naming it is used, so registering the Manrope weight files late risks
    // a stale substitution sticking around for that first caller.
    Theme::registerApplicationFonts();
    // Registering the font files above only makes Manrope AVAILABLE — it's
    // not the actual default until something requests it. Without this,
    // every widget that never calls Theme::font() explicitly (a
    // QFormLayout's auto-generated row QLabel, QDialogButtonBox, etc.)
    // silently falls back to whatever generic font Qt/the platform picks,
    // never matching the design system.
    QFont appFont = Theme::font(Theme::TextStyle::Body);
#ifdef Q_OS_WIN
    // Font smoothing turned off in the system: no antialiasing either. Every
    // Theme::font() builds on this font, so they all inherit it.
    if (fontSmoothing == FontSmoothing::Off)
        appFont.setStyleStrategy(QFont::NoAntialias);
    // Qt's FreeType engine hints fully on Windows by default, which snaps
    // every glyph's advance to whole pixels: letter gaps came out uneven
    // and jumped by a pixel when a label turned bold (the sidebar's
    // selected item). Vertical-only hinting keeps the font's own advances,
    // placed at subpixel positions — as on Linux with fontconfig's
    // hintslight.
    appFont.setHintingPreference(QFont::PreferVerticalHinting);
#endif
    QApplication::setFont(appFont);
    App::DesktopCore core;
    SignIn::setUpBrowser(core.browserSignIn());
    core.analytics().configure(QStringLiteral(CLOUDMUS_GA4_MEASUREMENT_ID), QStringLiteral(CLOUDMUS_VERSION));
    core.analytics().setDebugView(debugLoggingRequested());
    // --update-from=<x.y.z>: check for updates as if that version were
    // running — to try the whole update flow from a dev build, which
    // otherwise is neither checked at startup nor older than any release.
    // --update-feed=<url>: from a feed of one's own (GitHub's releases
    // JSON), with a package not released yet.
    // --highlights-feed=<url>: release highlights index from a URL of one's own.
    QString updateVersion = QStringLiteral(CLOUDMUS_VERSION);
    QUrl updateFeed;
    QUrl highlightsFeed;
    for (const QString& argument : app.arguments()) {
        if (argument.startsWith(QLatin1String("--update-from=")))
            updateVersion = argument.mid(QLatin1String("--update-from=").size());
        else if (argument.startsWith(QLatin1String("--update-feed=")))
            updateFeed = QUrl(argument.mid(QLatin1String("--update-feed=").size()));
        else if (argument.startsWith(QLatin1String("--highlights-feed=")))
            highlightsFeed = QUrl(argument.mid(QLatin1String("--highlights-feed=").size()));
    }
    if (updateFeed.isValid())
        core.updates().configure(updateVersion, updateFeed);
    else
        core.updates().configure(updateVersion);
    core.highlightsFeed().setVersion(updateVersion);
    if (highlightsFeed.isValid())
        core.highlightsFeed().setUrl(highlightsFeed);
    Config::Settings& settings = core.settings();
    Rpc::SourceManager& sourceManager = core.sourceManager();
    Playback::PlaybackController& playback = core.playback();

    // Before glass, whose default depends on it, and the stylesheet.
    Ui::Settings::InterfacePage::applyColorScheme(settings.colorScheme());
    Ui::Settings::StartupPage::applyTrayPanel(settings.trayPanel());
    auto& powerSaver = Power::PowerSaver::instance();
    powerSaver.setMode(settings.powerSaverMode());
    powerSaver.setFps(settings.ambientFps());
    auto& systemPowerSaver = Integration::SystemPowerSaver::instance();
    const auto applySystemPower = [&]() { powerSaver.setSystemSaving(systemPowerSaver.saving()); };
    QObject::connect(&systemPowerSaver, &Integration::SystemPowerSaver::changed, &app, applySystemPower);
    applySystemPower();
    Integration::TrayIcon::setClickShowsWindow(settings.trayClickShowsWindow());
#ifdef Q_OS_MACOS
    Integration::DockTile::setShowsCover(settings.dockShowsCover());
#endif
    // Before the stylesheet and any window: both are built for glass or
    // not, and a window can't gain an alpha channel once created.
    Theme::setGlassEnabled(Theme::glassWanted(settings.glassBackground())
        && Integration::WindowGlass::support() != Integration::WindowGlass::Support::None);
    Theme::applyGlobalStyleSheet(app);
    new Theme::FocusRing(&app);
#ifdef Q_OS_WIN
    static Integration::FirstFrameBackground firstFrameBackground;
    app.installNativeEventFilter(&firstFrameBackground);
#endif
    new Ui::ThemedToolTip(&app); // global service, not tied to any specific widget — see its own class doc
    // The window icon goes to the compositor as rasters — X11's
    // _NET_WM_ICON, Wayland's xdg-toplevel-icon — in exactly the sizes
    // QIcon::availableSizes() lists. Alt+Tab-style switchers show those
    // rasters, unlike the taskbar (which takes the .desktop file's Icon=).
    // A bare SVG lists no sizes, so Qt sends one modest default that gets
    // upscaled blurry; a single 512px one gets downscaled by KWin with
    // jagged edges. A ladder of sizes rendered from the SVG lets the
    // compositor pick one close to what it draws.
    const QIcon logo(QStringLiteral(":/icons/icons/logo.svg"));
#ifdef Q_OS_MACOS
    // Windows have no icons on macOS; the Dock's one is drawn on its own.
    Integration::DockIcon::setIcon(logo);
#else
    QIcon appIcon;
    for (int side : { 16, 22, 24, 32, 48, 64, 96, 128, 192, 256, 512 })
        appIcon.addPixmap(logo.pixmap(QSize(side, side), 1.0));
    QApplication::setWindowIcon(appIcon);
#endif
#ifdef Q_OS_WIN
    // Before the first notification, which Windows 11 heads with the name
    // registered for the AppUserModelID set above.
    Integration::AppIdentity::registerAppUserModelId(appIcon);
#endif
    QApplication::setQuitOnLastWindowClosed(false); // closing to tray must not exit the app

    // --introduction: show the first launch's slides, to try them. Before the
    // window, which opens with them. That's no new install; one that is has
    // them open by itself.
    bool newInstall = false;
    if (app.arguments().contains(QLatin1String("--introduction"))) {
        core.introduction().open();
    } else {
        core.introduction().openIfNew();
        newInstall = core.introduction().isOpen();
    }
    Ui::WindowHost windowHost(core);
    // A later launch brings this window up; a duplicate start at login
    // mustn't. Its arguments (a track file to queue, say) are not acted on
    // yet.
    QObject::connect(&singleInstance, &App::SingleInstance::launched, &windowHost,
        [&windowHost](const App::SingleInstance::Launch& launch) {
            if (!launch.arguments.contains(QLatin1String(Integration::Autostart::kLaunchedAtLoginArgument)))
                windowHost.bringToFront(launch.activationToken);
        });

    Integration::TrayIcon tray(windowHost, core.nowPlaying(), core.playlistEditing(), core.hotkeys());
    QObject::connect(&tray, &Integration::TrayIcon::quitRequested, &windowHost, &Ui::WindowHost::quit);
    const auto trayUsed = [&core]() { core.analytics().recordControlUsed(QStringLiteral("tray")); };
    QObject::connect(tray.systemTrayIcon(), &QSystemTrayIcon::activated, &core.analytics(), trayUsed);
    if (QMenu* trayMenu = tray.systemTrayIcon()->contextMenu())
        QObject::connect(trayMenu, &QMenu::triggered, &core.analytics(), trayUsed);

#ifdef Q_OS_WIN
    // Deferred to the event loop's first idle turn, not constructed here
    // and now: SmtcService's first WinRT/COM calls (activating
    // SystemMediaTransportControls, several synchronous round trips) can
    // take a noticeable moment on a cold process, and running them ahead
    // of windowHost.show() below was found to cost the window its DWM
    // open/restore-from-minimize animation — apparently a show() that
    // lands noticeably later than process start no longer reads to
    // Explorer as a fresh launch. unique_ptr, not a value: both need
    // playback/core, not available this early with default construction,
    // and both must still outlive main()'s own return.
    std::unique_ptr<Integration::SmtcService> smtc;
    std::unique_ptr<Integration::TaskbarThumbButtons> taskbarThumbButtons;
    QTimer::singleShot(0, &windowHost, [&]() {
        smtc = std::make_unique<Integration::SmtcService>(playback, core.coverArtCache());
        taskbarThumbButtons = std::make_unique<Integration::TaskbarThumbButtons>(windowHost, playback);
        QObject::connect(smtc.get(), &Integration::SmtcService::commandReceived, &core.analytics(),
            [&core]() { core.analytics().recordControlUsed(QStringLiteral("media_controls")); });
        QObject::connect(taskbarThumbButtons.get(), &Integration::TaskbarThumbButtons::buttonClicked, &core.analytics(),
            [&core]() { core.analytics().recordControlUsed(QStringLiteral("taskbar")); });
    });
#elif defined(Q_OS_LINUX)
    Integration::MprisService mpris(playback, core.nowPlaying(), core.coverArtCache());
    QObject::connect(&mpris, &Integration::MprisService::quitRequested, &windowHost, &Ui::WindowHost::quit);
    QObject::connect(&mpris, &Integration::MprisService::commandReceived, &core.analytics(),
        [&core]() { core.analytics().recordControlUsed(QStringLiteral("media_controls")); });
    QObject::connect(&mpris, &Integration::MprisService::raiseRequested, &windowHost,
        [&windowHost]() { windowHost.bringToFront(); });
#elif defined(Q_OS_MACOS)
    Integration::NowPlayingCenter nowPlayingCenter(playback, core.nowPlaying(), core.coverArtCache());
    QObject::connect(&nowPlayingCenter, &Integration::NowPlayingCenter::commandReceived, &core.analytics(),
        [&core]() { core.analytics().recordControlUsed(QStringLiteral("media_controls")); });
    Integration::DockTile dockTile(core.nowPlaying(), core.coverArtCache());
    QObject::connect(dockTile.menu(), &QMenu::triggered, &core.analytics(),
        [&core]() { core.analytics().recordControlUsed(QStringLiteral("dock")); });
#endif

    Integration::NotificationToast notificationToast(tray.systemTrayIcon());
    // The notification carries the track's cover from the UI's own cache.
    // If it's still loading, the notification goes out right away without
    // it and is updated in place once it arrives (while still on screen).
    struct PendingCover {
        QString url;
        QString title;
        QString artists;
    };
    auto pendingCover = std::make_shared<PendingCover>();
    const QSize notificationCoverSize(256, 256);
    Covers::CoverArtCache* coverCache = &core.coverArtCache();
    QObject::connect(&playback, &Playback::PlaybackController::trackChanged, &notificationToast,
        [&notificationToast, &settings, coverCache, pendingCover, notificationCoverSize](
            const Track& track, const QString&) {
            if (!settings.trackNotifications())
                return;
            QString artists;
            for (int i = 0; i < track.artists.size(); ++i) {
                if (i > 0)
                    artists += QStringLiteral(", ");
                artists += track.artists[i].name;
            }
            QString coverUrl = track.coverUrl.value_or(QString());
            if (coverUrl.isEmpty() && track.album.has_value())
                coverUrl = track.album->coverUrl.value_or(QString());
            const QPixmap cover = coverUrl.isEmpty() ? QPixmap() : coverCache->pixmap(coverUrl, notificationCoverSize);
            *pendingCover = { cover.isNull() ? coverUrl : QString(), track.title, artists };
            notificationToast.showTrackChange(track.title, artists, cover);
        });
    // Clicking the notification brings the player window up — out of the
    // tray, from minimized, or from behind other windows.
    QObject::connect(&notificationToast, &Integration::NotificationToast::activated, &windowHost,
        [&windowHost](const QString& activationToken) { windowHost.bringToFront(activationToken); });
    QObject::connect(coverCache, &Covers::CoverArtCache::pixmapReady, &notificationToast,
        [&notificationToast, coverCache, pendingCover, notificationCoverSize](const QString& url) {
            if (pendingCover->url.isEmpty() || url != pendingCover->url)
                return;
            const QPixmap cover = coverCache->pixmap(url, notificationCoverSize);
            if (cover.isNull())
                return; // another size of the same URL landed; ours is still coming
            pendingCover->url.clear();
            notificationToast.updateCover(pendingCover->title, pendingCover->artists, cover);
        });

    // Hotkeys: the ones inside the window (AppShortcuts) and, where the
    // desktop has a way to, global ones. Both do their action through the
    // same Dispatcher; the backend only tells which key was pressed.
    Hotkeys::Registry& hotkeys = core.hotkeys();
    Hotkeys::Dispatcher& hotkeyDispatcher = core.hotkeyDispatcher();
    Ui::AppShortcuts appShortcuts(windowHost, hotkeys, hotkeyDispatcher);
    QObject::connect(&appShortcuts, &Ui::AppShortcuts::triggered, &core.analytics(),
        [&core]() { core.analytics().recordControlUsed(QStringLiteral("window_shortcut")); });
    const std::unique_ptr<Integration::GlobalHotkeys> globalHotkeys = Integration::createGlobalHotkeys();
    const auto pushHotkeyEntries = [&hotkeys, &globalHotkeys]() {
        QList<Integration::GlobalHotkeys::Entry> entries;
        for (const Hotkeys::Binding& binding : hotkeys.bindings()) {
            const Hotkeys::ActionInfo& info = Hotkeys::info(binding.action);
            entries.append({ info.id, info.description(), binding.key, binding.global });
        }
        globalHotkeys->setEntries(entries);
    };
    const auto pushHotkeyState = [&hotkeys, &globalHotkeys]() {
        hotkeys.setGlobalState(
            globalHotkeys->support(), globalHotkeys->unavailableReason(), globalHotkeys->canConfigureInSystem());
    };
    QObject::connect(&hotkeys, &Hotkeys::Registry::bindingsChanged, globalHotkeys.get(), pushHotkeyEntries);
    // The system lists these by their descriptions.
    QObject::connect(&core.translator(), &I18n::Translator::languageChanged, globalHotkeys.get(), pushHotkeyEntries);
    QObject::connect(&hotkeys, &Hotkeys::Registry::configureInSystemRequested, globalHotkeys.get(),
        [&globalHotkeys]() { globalHotkeys->configureInSystem(); });
    QObject::connect(globalHotkeys.get(), &Integration::GlobalHotkeys::activated, &hotkeyDispatcher,
        [&hotkeyDispatcher, &core](const QString& id, const QString& token) {
            core.analytics().recordControlUsed(QStringLiteral("global_hotkey"));
            hotkeyDispatcher.trigger(id, token);
        });
    QObject::connect(
        globalHotkeys.get(), &Integration::GlobalHotkeys::failedChanged, &hotkeys, &Hotkeys::Registry::setFailedIds);
    QObject::connect(globalHotkeys.get(), &Integration::GlobalHotkeys::systemKeyChanged, &hotkeys,
        &Hotkeys::Registry::adoptSystemKey);
    QObject::connect(globalHotkeys.get(), &Integration::GlobalHotkeys::systemTriggersChanged, &hotkeys,
        &Hotkeys::Registry::setSystemTriggers);
    QObject::connect(globalHotkeys.get(), &Integration::GlobalHotkeys::stateChanged, &hotkeys, pushHotkeyState);
    pushHotkeyEntries();
    pushHotkeyState();

    // Out of the tray a window that is hidden or behind others, away a
    // window that is in front.
    QObject::connect(&hotkeyDispatcher, &Hotkeys::Dispatcher::showPlayerRequested, &windowHost,
        [&windowHost](const QString& activationToken) {
            if (windowHost.isOnScreen() && windowHost.window()->isActiveWindow())
                windowHost.toggleShown();
            else
                windowHost.bringToFront(activationToken);
        });
#ifdef Q_OS_MACOS
    // In the tray the app stays in the Dock: a click on its icon brings the
    // window back, as it does for any app with its windows closed.
    Integration::DockIcon::setReopenHandler([&windowHost]() { windowHost.bringToFront(); });
    // Cmd+Q quits through a hold (Chrome-style), so a stray tap doesn't
    // stop the music: QuitKeyMac takes the key before AppKit could run
    // the menu bar's Quit equivalent, and HoldToQuit counts the hold.
    // Destroyed before holdToQuit (declaration order) and before
    // windowHost, which it outlives here.
    Ui::HoldToQuit holdToQuit;
    QObject::connect(&holdToQuit, &Ui::HoldToQuit::quitRequested, &windowHost, &Ui::WindowHost::quit);
    Integration::QuitKeyMac quitKey(holdToQuit);
#endif
    QObject::connect(&hotkeyDispatcher, &Hotkeys::Dispatcher::noticeRequested, &notificationToast,
        [&notificationToast, coverCache, notificationCoverSize](const Hotkeys::Dispatcher::Notice& notice) {
            const QPixmap cover
                = notice.coverUrl.isEmpty() ? QPixmap() : coverCache->pixmap(notice.coverUrl, notificationCoverSize);
            notificationToast.showNotice(notice.title, notice.body, cover);
        });

    QObject::connect(&windowHost, &Ui::WindowHost::aboutToReallyQuit, &windowHost, [&sourceManager, &core]() {
        // Queued usage events go out while the backends shut down; the app
        // quits once both are done, whichever finishes last.
        auto remaining = std::make_shared<int>(2);
        auto done = [remaining]() {
            if (--*remaining == 0)
                qApp->quit();
        };
        core.listeningTime().finish();
        core.analytics().flush(2000, done);
        shutdownAll(sourceManager, done).detach();
    });

#ifndef Q_OS_WIN
    // kill, Ctrl+C, the session ending: quit as the Quit menu item does.
    // A second one while that is under way ends the app at once, the way it
    // would have without this — the backends still get SIGTERM then
    // (PR_SET_PDEATHSIG, see Rpc::NdjsonTransport::start()).
    Integration::QuitSignals quitSignals;
    QObject::connect(&quitSignals, &Integration::QuitSignals::received, &windowHost,
        [&windowHost, quitting = false](int signal) mutable {
            if (quitting) {
                std::signal(signal, SIG_DFL);
                std::raise(signal);
                return;
            }
            quitting = true;
            qInfo() << "cloudmus-qt: quitting on signal" << signal;
            windowHost.quit();
        });
#endif

    Ui::UpdateFlow updateFlow(core.updateScreen(), core.highlightsScreen(), windowHost, core.analytics());
    // --star-prompt: show the GitHub star prompt right away, to try it,
    // without counting days or remembering it was shown.
    Ui::StarPromptFlow starPromptFlow(
        core.starPrompt(), windowHost, app.arguments().contains(QLatin1String("--star-prompt")));

    sourceManager.startAll();

    Integration::Autostart::refresh();
    const bool launchedAtLogin
        = app.arguments().contains(QLatin1String(Integration::Autostart::kLaunchedAtLoginArgument));
    {
        App::Analytics::LaunchInfo launch;
        launch.atLogin = launchedAtLogin;
        launch.hidden = launchedAtLogin && settings.startHiddenAtLogin();
        switch (settings.colorScheme()) {
            case Config::Settings::ColorScheme::System:
                launch.theme = QStringLiteral("system");
                break;
            case Config::Settings::ColorScheme::Light:
                launch.theme = QStringLiteral("light");
                break;
            case Config::Settings::ColorScheme::Dark:
                launch.theme = QStringLiteral("dark");
                break;
        }
        launch.glass = Theme::glassEnabled();
        launch.uiLanguage = settings.language().isEmpty() ? QStringLiteral("system") : settings.language();
        core.analytics().recordLaunch(launch);
        core.analytics().recordCrashes(int(crashReports.size()));
    }
    if (launchedAtLogin && settings.startHiddenAtLogin()) {
        // At login the panel hosting the tray may come up after us. Wait a
        // while for it rather than showing the window right away — but
        // never stay invisible with no tray icon to bring the window back.
        auto* trayWait = new QTimer(&windowHost);
        trayWait->setInterval(500);
        auto waited = std::make_shared<int>(0);
        QObject::connect(trayWait, &QTimer::timeout, &windowHost, [trayWait, waited, &windowHost]() {
            constexpr int kMaxWaitMs = 10000;
            if (QSystemTrayIcon::isSystemTrayAvailable()) {
                trayWait->deleteLater();
                return;
            }
            *waited += trayWait->interval();
            if (*waited >= kMaxWaitMs) {
                qInfo() << "No system tray after" << kMaxWaitMs << "ms; showing the window";
                trayWait->deleteLater();
                windowHost.show();
            }
        });
        if (!QSystemTrayIcon::isSystemTrayAvailable())
            trayWait->start();
        else
            trayWait->deleteLater();
    } else {
        windowHost.show();
    }
    updateFlow.showWhatsNewAfterUpdate(newInstall);
    updateFlow.checkAtStartup();

    return QApplication::exec();
}
