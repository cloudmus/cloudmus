#include "Settings.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStandardPaths>

#include <limits>
#include <utility>

#include "CoverArtCache.h"
#include "DiskSpace.h"
#include "Guests.h"
#include "Paths.h"
#include "Speakers.h"

namespace Config {

namespace {
constexpr qint64 kMegabyte = 1024 * 1024;
// Stored by name, not by enum value, so reordering the enum can't
// reinterpret an existing config.
constexpr std::pair<Settings::DownloadLayout, const char*> kDownloadLayoutNames[] = {
    { Settings::DownloadLayout::Flat, "flat" },
    { Settings::DownloadLayout::BySource, "source" },
    { Settings::DownloadLayout::ByArtist, "artist" },
    { Settings::DownloadLayout::ByArtistAlbum, "artistAlbum" },
};

QString configFilePath()
{
    return configHome() + QStringLiteral("/cloudmus/fronts/qt/config.ini");
}
} // namespace

Settings::Settings(const QString& filePath)
    : settings_(filePath.isEmpty() ? configFilePath() : filePath, QSettings::IniFormat)
{
    restrictPermissions();
}

void Settings::restrictPermissions()
{
    // Owner-only: the file holds proxy passwords. Re-applied on every
    // start and after writing them, in case the file was just created or
    // rewritten with the umask's permissions.
    if (QFile::exists(settings_.fileName()))
        QFile::setPermissions(settings_.fileName(), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

QByteArray Settings::windowGeometry() const { return settings_.value(QStringLiteral("window/geometry")).toByteArray(); }

void Settings::setWindowGeometry(const QByteArray& geometry)
{
    settings_.setValue(QStringLiteral("window/geometry"), geometry);
}

QSize Settings::windowNormalSize() const { return settings_.value(QStringLiteral("window/normalSize")).toSize(); }

void Settings::setWindowNormalSize(const QSize& size) { settings_.setValue(QStringLiteral("window/normalSize"), size); }

QByteArray Settings::settingsDialogGeometry() const
{
    return settings_.value(QStringLiteral("settingsDialog/geometry")).toByteArray();
}

void Settings::setSettingsDialogGeometry(const QByteArray& geometry)
{
    settings_.setValue(QStringLiteral("settingsDialog/geometry"), geometry);
}

namespace {
// A hand-edited or broken value can't shut a pane or push it past the other.
double splitFraction(const QSettings& settings, const QString& key, double fallback)
{
    bool ok = false;
    const double value = settings.value(key, fallback).toDouble(&ok);
    return ok && value > 0.0 && value < 1.0 ? value : fallback;
}
} // namespace

// Default a quarter: 240px of the default 960px window.
double Settings::sidebarFraction() const
{
    return splitFraction(settings_, QStringLiteral("window/sidebarFraction"), 0.25);
}

void Settings::setSidebarFraction(double fraction)
{
    settings_.setValue(QStringLiteral("window/sidebarFraction"), fraction);
}

// Default 60/40 in favor of the hero panel over the track list, per the UI
// design.
double Settings::heroPanelFraction() const
{
    return splitFraction(settings_, QStringLiteral("window/heroPanelFraction"), 0.6);
}

void Settings::setHeroPanelFraction(double fraction)
{
    settings_.setValue(QStringLiteral("window/heroPanelFraction"), fraction);
}

Settings::ActivePlaylistRef Settings::lastActivePlaylist() const
{
    return { settings_.value(QStringLiteral("playback/activeSourceId")).toString(),
        settings_.value(QStringLiteral("playback/activePlaylistId")).toString(),
        settings_.value(QStringLiteral("playback/activePlaylistKind")).toString() };
}

void Settings::setLastActivePlaylist(const ActivePlaylistRef& ref)
{
    const ActivePlaylistRef previous = lastActivePlaylist();
    if (previous.sourceId != ref.sourceId || previous.playlistId != ref.playlistId || previous.kind != ref.kind) {
        settings_.remove(QStringLiteral("playback/activeTrackId"));
        settings_.remove(QStringLiteral("playback/activeTrackIndex"));
    }
    settings_.setValue(QStringLiteral("playback/activeSourceId"), ref.sourceId);
    settings_.setValue(QStringLiteral("playback/activePlaylistId"), ref.playlistId);
    settings_.setValue(QStringLiteral("playback/activePlaylistKind"), ref.kind);
}

QString Settings::lastActiveTrackId() const
{
    return settings_.value(QStringLiteral("playback/activeTrackId")).toString();
}

int Settings::lastActiveTrackIndex() const
{
    return settings_.value(QStringLiteral("playback/activeTrackIndex"), -1).toInt();
}

qint64 Settings::lastActivePositionMs() const
{
    return settings_.value(QStringLiteral("playback/activePositionMs"), 0).toLongLong();
}

void Settings::setLastActivePositionMs(qint64 positionMs)
{
    settings_.setValue(QStringLiteral("playback/activePositionMs"), positionMs);
}

void Settings::setLastActiveTrack(const QString& trackId, int index)
{
    if (trackId != lastActiveTrackId())
        settings_.setValue(QStringLiteral("playback/activePositionMs"), 0);
    settings_.setValue(QStringLiteral("playback/activeTrackId"), trackId);
    settings_.setValue(QStringLiteral("playback/activeTrackIndex"), index);
}

bool Settings::resumePlaybackAtStartup() const
{
    return settings_.value(QStringLiteral("playback/resumeAtStartup"), false).toBool();
}

void Settings::setResumePlaybackAtStartup(bool on)
{
    settings_.setValue(QStringLiteral("playback/resumeAtStartup"), on);
}

bool Settings::wasPlaying() const { return settings_.value(QStringLiteral("playback/wasPlaying"), false).toBool(); }

void Settings::setWasPlaying(bool playing)
{
    if (playing != wasPlaying())
        settings_.setValue(QStringLiteral("playback/wasPlaying"), playing);
}

QStringList Settings::sidebarCollapsed() const
{
    return settings_.value(QStringLiteral("sidebar/collapsed")).toStringList();
}

void Settings::setSidebarCollapsed(const QStringList& keys)
{
    settings_.setValue(QStringLiteral("sidebar/collapsed"), keys);
}

QString Settings::sidebarSelection() const { return settings_.value(QStringLiteral("sidebar/selection")).toString(); }

void Settings::setSidebarSelection(const QString& key) { settings_.setValue(QStringLiteral("sidebar/selection"), key); }

QString Settings::webRemoteSpeakerFormat() const
{
    const auto name = settings_.value(QStringLiteral("webRemote/speakerFormat")).toString();
    return WebRemote::isSpeakerFormat(name) ? name : QString(WebRemote::soundFormat(WebRemote::defaultSpeakerFormat).name);
}

void Settings::setWebRemoteSpeakerFormat(const QString& name)
{
    if (WebRemote::isSpeakerFormat(name))
        settings_.setValue(QStringLiteral("webRemote/speakerFormat"), name);
}

QString Settings::webRemoteSpeakerPlace() const
{
    const QString place = settings_.value(QStringLiteral("webRemote/speakerPlace")).toString();
    return WebRemote::speakerPlace(place) ? place : QStringLiteral("stereo");
}

void Settings::setWebRemoteSpeakerPlace(const QString& place)
{
    if (WebRemote::speakerPlace(place))
        settings_.setValue(QStringLiteral("webRemote/speakerPlace"), place);
}

double Settings::webRemoteSpeakerOffsetMs() const
{
    return WebRemote::clampedSpeakerOffset(settings_.value(QStringLiteral("webRemote/speakerOffsetMs")).toDouble());
}

void Settings::setWebRemoteSpeakerOffsetMs(double ms)
{
    settings_.setValue(QStringLiteral("webRemote/speakerOffsetMs"), WebRemote::clampedSpeakerOffset(ms));
}

int Settings::webRemoteSpeakerTrim() const
{
    return qBound(0, settings_.value(QStringLiteral("webRemote/speakerTrim"), 100).toInt(), 100);
}

void Settings::setWebRemoteSpeakerTrim(int percent)
{
    settings_.setValue(QStringLiteral("webRemote/speakerTrim"), qBound(0, percent, 100));
}

QString Settings::webRemoteMicrophone() const
{
    return settings_.value(QStringLiteral("webRemote/microphone")).toString();
}

void Settings::setWebRemoteMicrophone(const QString& id)
{
    settings_.setValue(QStringLiteral("webRemote/microphone"), id);
}

bool Settings::webRemoteSyncCheck() const
{
    return settings_.value(QStringLiteral("webRemote/syncCheck"), false).toBool();
}

void Settings::setWebRemoteSyncCheck(bool on)
{
    settings_.setValue(QStringLiteral("webRemote/syncCheck"), on);
}

bool Settings::webRemoteSpeakersAllowed() const
{
    return settings_.value(QStringLiteral("webRemote/speakersAllowed"), false).toBool();
}

void Settings::setWebRemoteSpeakersAllowed(bool allowed)
{
    settings_.setValue(QStringLiteral("webRemote/speakersAllowed"), allowed);
}

bool Settings::webRemoteEnabled() const { return settings_.value(QStringLiteral("webRemote/enabled"), false).toBool(); }

void Settings::setWebRemoteEnabled(bool enabled) { settings_.setValue(QStringLiteral("webRemote/enabled"), enabled); }

QString Settings::webRemoteKey() const { return settings_.value(QStringLiteral("webRemote/key")).toString(); }

void Settings::setWebRemoteKey(const QString& key)
{
    settings_.setValue(QStringLiteral("webRemote/key"), key);
    settings_.sync();
    restrictPermissions();
}

quint16 Settings::webRemotePort() const { return settings_.value(QStringLiteral("webRemote/port")).value<quint16>(); }

void Settings::setWebRemotePort(quint16 port) { settings_.setValue(QStringLiteral("webRemote/port"), port); }

QString Settings::webRemoteHost() const { return settings_.value(QStringLiteral("webRemote/host")).toString(); }

void Settings::setWebRemoteHost(const QString& host) { settings_.setValue(QStringLiteral("webRemote/host"), host); }

QList<BlockedRemoteGuest> Settings::webRemoteBlockedGuests() const
{
    const QByteArray raw = settings_.value(QStringLiteral("webRemote/blocked")).toString().toUtf8();
    const QJsonDocument doc = QJsonDocument::fromJson(raw);
    if (!doc.isArray())
        return { };
    QList<BlockedRemoteGuest> result;
    for (const QJsonValue& value : doc.array()) {
        const QJsonObject obj = value.toObject();
        const QString id = obj.value(QStringLiteral("id")).toString();
        const QString clientId = obj.value(QStringLiteral("clientId")).toString();
        const QString peerIp = obj.value(QStringLiteral("peerIp")).toString();
        const QString emoji = obj.value(QStringLiteral("emoji")).toString();
        if (id.isEmpty() || (clientId.isEmpty() && peerIp.isEmpty()))
            continue;
        result.append({ id, clientId, peerIp, emoji });
    }
    return result;
}

void Settings::setWebRemoteBlockedGuests(const QList<BlockedRemoteGuest>& guests)
{
    if (guests.isEmpty()) {
        settings_.remove(QStringLiteral("webRemote/blocked"));
        return;
    }
    QJsonArray array;
    for (const BlockedRemoteGuest& guest : guests) {
        QJsonObject obj {
            { QStringLiteral("id"), guest.id },
            { QStringLiteral("emoji"), guest.emoji },
        };
        if (!guest.clientId.isEmpty())
            obj.insert(QStringLiteral("clientId"), guest.clientId);
        if (!guest.peerIp.isEmpty())
            obj.insert(QStringLiteral("peerIp"), guest.peerIp);
        array.append(obj);
    }
    settings_.setValue(
        QStringLiteral("webRemote/blocked"), QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact)));
}

int Settings::webRemoteActivitySeconds() const
{
    return qBound(WebRemote::kActivityDisplayMinSeconds,
        settings_.value(QStringLiteral("webRemote/activitySeconds"), WebRemote::kActivityDisplayDefaultSeconds).toInt(),
        WebRemote::kActivityDisplayMaxSeconds);
}

void Settings::setWebRemoteActivitySeconds(int seconds)
{
    const QString key = QStringLiteral("webRemote/activitySeconds");
    seconds = qBound(WebRemote::kActivityDisplayMinSeconds, seconds, WebRemote::kActivityDisplayMaxSeconds);
    if (seconds == WebRemote::kActivityDisplayDefaultSeconds)
        settings_.remove(key);
    else
        settings_.setValue(key, seconds);
}

int Settings::volume() const { return settings_.value(QStringLiteral("playback/volume"), 100).toInt(); }

void Settings::setVolume(int volume0To100) { settings_.setValue(QStringLiteral("playback/volume"), volume0To100); }

int Settings::quietVolume() const { return settings_.value(QStringLiteral("playback/quietVolume"), 30).toInt(); }

void Settings::setQuietVolume(int volume0To100)
{
    settings_.setValue(QStringLiteral("playback/quietVolume"), volume0To100);
}

bool Settings::quiet() const { return settings_.value(QStringLiteral("playback/quiet")).toBool(); }

void Settings::setQuiet(bool on) { settings_.setValue(QStringLiteral("playback/quiet"), on); }

bool Settings::shuffle() const { return settings_.value(QStringLiteral("playback/shuffle")).toBool(); }

void Settings::setShuffle(bool on) { settings_.setValue(QStringLiteral("playback/shuffle"), on); }

Playback::RepeatMode Settings::repeatMode() const
{
    const QString value = settings_.value(QStringLiteral("playback/repeat")).toString();
    if (value == QStringLiteral("all"))
        return Playback::RepeatMode::All;
    if (value == QStringLiteral("one"))
        return Playback::RepeatMode::One;
    return Playback::RepeatMode::Off;
}

void Settings::setRepeatMode(Playback::RepeatMode mode)
{
    const char* value = mode == Playback::RepeatMode::All ? "all" : mode == Playback::RepeatMode::One ? "one" : "off";
    settings_.setValue(QStringLiteral("playback/repeat"), QString::fromLatin1(value));
}

QString Settings::lastSourceId() const { return settings_.value(QStringLiteral("playback/lastSourceId")).toString(); }

void Settings::setLastSourceId(const QString& sourceId)
{
    settings_.setValue(QStringLiteral("playback/lastSourceId"), sourceId);
}

std::optional<bool> Settings::glassBackground() const
{
    const QString key = QStringLiteral("window/glass");
    if (!settings_.contains(key))
        return std::nullopt;
    return settings_.value(key).toBool();
}

void Settings::setGlassBackground(bool on) { settings_.setValue(QStringLiteral("window/glass"), on); }

QString Settings::language() const { return settings_.value(QStringLiteral("ui/language")).toString(); }

void Settings::setLanguage(const QString& code)
{
    const QString key = QStringLiteral("ui/language");
    if (code.isEmpty())
        settings_.remove(key);
    else
        settings_.setValue(key, code);
}

Settings::ColorScheme Settings::colorScheme() const
{
    const QString value = settings_.value(QStringLiteral("window/colorScheme")).toString();
    if (value == QLatin1String("light"))
        return ColorScheme::Light;
    if (value == QLatin1String("dark"))
        return ColorScheme::Dark;
    return ColorScheme::System;
}

void Settings::setColorScheme(ColorScheme scheme)
{
    const QString key = QStringLiteral("window/colorScheme");
    if (scheme == ColorScheme::System)
        settings_.remove(key);
    else
        settings_.setValue(key, scheme == ColorScheme::Dark ? QStringLiteral("dark") : QStringLiteral("light"));
}

Settings::TrayPanel Settings::trayPanel() const
{
    const QString value = settings_.value(QStringLiteral("tray/panel")).toString();
    if (value == QLatin1String("light"))
        return TrayPanel::Light;
    if (value == QLatin1String("dark"))
        return TrayPanel::Dark;
    return TrayPanel::Auto;
}

void Settings::setTrayPanel(TrayPanel panel)
{
    const QString key = QStringLiteral("tray/panel");
    if (panel == TrayPanel::Auto)
        settings_.remove(key);
    else
        settings_.setValue(key, panel == TrayPanel::Dark ? QStringLiteral("dark") : QStringLiteral("light"));
}

Power::PowerSaver::Mode Settings::powerSaverMode() const
{
    const QString value = settings_.value(QStringLiteral("power/saver")).toString();
    if (value == QLatin1String("off"))
        return Power::PowerSaver::Mode::Off;
    if (value == QLatin1String("on"))
        return Power::PowerSaver::Mode::On;
    return Power::PowerSaver::Mode::Auto;
}

void Settings::setPowerSaverMode(Power::PowerSaver::Mode mode)
{
    const QString key = QStringLiteral("power/saver");
    if (mode == Power::PowerSaver::Mode::Auto)
        settings_.remove(key);
    else
        settings_.setValue(key, mode == Power::PowerSaver::Mode::On ? QStringLiteral("on") : QStringLiteral("off"));
}

int Settings::ambientFps() const { return settings_.value(QStringLiteral("power/ambientFps"), 5).toInt(); }

void Settings::setAmbientFps(int fps)
{
    const QString key = QStringLiteral("power/ambientFps");
    if (fps == 5)
        settings_.remove(key);
    else
        settings_.setValue(key, fps);
}

bool Settings::holidayMood() const { return settings_.value(QStringLiteral("ui/holidayMood"), true).toBool(); }

void Settings::setHolidayMood(bool on) { settings_.setValue(QStringLiteral("ui/holidayMood"), on); }

bool Settings::trackNotifications() const
{
#ifdef Q_OS_WIN
    constexpr bool byDefault = false;
#else
    constexpr bool byDefault = true;
#endif
    return settings_.value(QStringLiteral("notifications/trackChange"), byDefault).toBool();
}

void Settings::setTrackNotifications(bool on) { settings_.setValue(QStringLiteral("notifications/trackChange"), on); }

std::optional<Settings::HotkeyConfig> Settings::hotkey(const QString& id) const
{
    const QString group = QStringLiteral("hotkeys/") + id + QLatin1Char('/');
    if (!settings_.contains(group + QStringLiteral("key")))
        return std::nullopt;
    HotkeyConfig config;
    config.key = settings_.value(group + QStringLiteral("key")).toString();
    config.global = settings_.value(group + QStringLiteral("global"), true).toBool();
    config.notify = settings_.value(group + QStringLiteral("notify"), true).toBool();
    config.sound = settings_.value(group + QStringLiteral("sound"), true).toBool();
    return config;
}

void Settings::setHotkey(const QString& id, const HotkeyConfig& config)
{
    const QString group = QStringLiteral("hotkeys/") + id + QLatin1Char('/');
    // An empty key is stored too (it means "none", not "default"), which is
    // why hotkey() looks for the key's presence.
    settings_.setValue(group + QStringLiteral("key"), config.key);
    settings_.setValue(group + QStringLiteral("global"), config.global);
    settings_.setValue(group + QStringLiteral("notify"), config.notify);
    settings_.setValue(group + QStringLiteral("sound"), config.sound);
}

void Settings::resetHotkey(const QString& id) { settings_.remove(QStringLiteral("hotkeys/") + id); }

QString Settings::skippedUpdateVersion() const
{
    return settings_.value(QStringLiteral("updates/skippedVersion")).toString();
}

void Settings::setSkippedUpdateVersion(const QString& version)
{
    settings_.setValue(QStringLiteral("updates/skippedVersion"), version);
}

QString Settings::highlightsSeenVersion() const
{
    return settings_.value(QStringLiteral("highlights/seenVersion")).toString();
}

void Settings::setHighlightsSeenVersion(const QString& version)
{
    settings_.setValue(QStringLiteral("highlights/seenVersion"), version);
}

bool Settings::closeMinimizesToTray() const
{
    return settings_.value(QStringLiteral("window/closeMinimizesToTray"), true).toBool();
}

void Settings::setCloseMinimizesToTray(bool value)
{
    settings_.setValue(QStringLiteral("window/closeMinimizesToTray"), value);
}

bool Settings::trayClickShowsWindow() const
{
    return settings_.value(QStringLiteral("tray/clickShowsWindow"), false).toBool();
}

void Settings::setTrayClickShowsWindow(bool value)
{
    settings_.setValue(QStringLiteral("tray/clickShowsWindow"), value);
}

bool Settings::dockShowsCover() const { return settings_.value(QStringLiteral("dock/showsCover"), false).toBool(); }

void Settings::setDockShowsCover(bool value) { settings_.setValue(QStringLiteral("dock/showsCover"), value); }

bool Settings::startHiddenAtLogin() const
{
    return settings_.value(QStringLiteral("window/startHiddenAtLogin"), true).toBool();
}

void Settings::setStartHiddenAtLogin(bool value)
{
    settings_.setValue(QStringLiteral("window/startHiddenAtLogin"), value);
}

QString Settings::defaultDownloadDirectory()
{
    // The XDG music folder (`xdg-user-dir MUSIC`, e.g. ~/Музыка) — also the
    // local-folder backend's default, so downloads show up there.
    return QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
}

QString Settings::downloadDirectory() const
{
    return settings_.value(QStringLiteral("download/directory"), defaultDownloadDirectory()).toString();
}

bool Settings::downloadsEnabled() const { return settings_.value(QStringLiteral("download/enabled"), false).toBool(); }

void Settings::setDownloadsEnabled(bool on) { settings_.setValue(QStringLiteral("download/enabled"), on); }

int Settings::preloadPlaylistTracks() const
{
    return qBound(0, settings_.value(QStringLiteral("preload/playlistTracks"), 3).toInt(), kMaxPreloadTracks);
}

void Settings::setPreloadPlaylistTracks(int tracks)
{
    settings_.setValue(QStringLiteral("preload/playlistTracks"), qBound(0, tracks, kMaxPreloadTracks));
}

int Settings::preloadRadioTracks() const
{
    return qBound(0, settings_.value(QStringLiteral("preload/radioTracks"), 2).toInt(), kMaxPreloadTracks);
}

void Settings::setPreloadRadioTracks(int tracks)
{
    settings_.setValue(QStringLiteral("preload/radioTracks"), qBound(0, tracks, kMaxPreloadTracks));
}

int Settings::preloadCacheMaxMb() const
{
    return qMax(0, settings_.value(QStringLiteral("preload/cacheMaxMb"), 1024).toInt());
}

void Settings::setPreloadCacheMaxMb(int megabytes)
{
    settings_.setValue(QStringLiteral("preload/cacheMaxMb"), qMax(0, megabytes));
}

int Settings::coversDiskMaxMb() const
{
    return qMax(0,
        settings_.value(QStringLiteral("covers/diskMaxMb"), int(Covers::CoverArtCache::kDefaultDiskBytes / kMegabyte))
            .toInt());
}

void Settings::setCoversDiskMaxMb(int megabytes)
{
    settings_.setValue(QStringLiteral("covers/diskMaxMb"), qMax(0, megabytes));
}

int Settings::coversMemoryMb() const
{
    return qMax(
        0, settings_.value(QStringLiteral("covers/memoryMb"), int(Covers::CoverArtCache::kDefaultMemoryBytes / kMegabyte))
              .toInt());
}

void Settings::setCoversMemoryMb(int megabytes)
{
    settings_.setValue(QStringLiteral("covers/memoryMb"), qMax(0, megabytes));
}

int Settings::diskReserveMb() const
{
    return qMax(
        0, settings_.value(QStringLiteral("storage/reserveMb"), Playback::DiskSpace::kDefaultReserveMb).toInt());
}

void Settings::setDiskReserveMb(int megabytes)
{
    settings_.setValue(QStringLiteral("storage/reserveMb"), qMax(0, megabytes));
}

bool Settings::analyticsEnabled() const { return settings_.value(QStringLiteral("analytics/enabled"), true).toBool(); }

void Settings::setAnalyticsEnabled(bool on)
{
    settings_.setValue(QStringLiteral("analytics/enabled"), on);
    settings_.sync();
    restrictPermissions();
}

bool Settings::crashReportsEnabled() const
{
    return settings_.value(QStringLiteral("crashReports/enabled"), true).toBool();
}

void Settings::setCrashReportsEnabled(bool on)
{
    settings_.setValue(QStringLiteral("crashReports/enabled"), on);
    settings_.sync();
    restrictPermissions();
}

bool Settings::crashReportsEnabledOnDisk()
{
    return QSettings(configFilePath(), QSettings::IniFormat)
        .value(QStringLiteral("crashReports/enabled"), true)
        .toBool();
}

QString Settings::analyticsClientId()
{
    const QString key = QStringLiteral("analytics/clientId");
    QString id = settings_.value(key).toString();
    // The web tag's own shape, "<random>.<first seen, Unix seconds>"; an
    // older random UUID is replaced.
    static const QRegularExpression shape(QStringLiteral("^\\d+\\.\\d+$"));
    if (!shape.match(id).hasMatch()) {
        id = QStringLiteral("%1.%2")
                 .arg(QRandomGenerator::global()->bounded(1, std::numeric_limits<int>::max()))
                 .arg(QDateTime::currentSecsSinceEpoch());
        settings_.setValue(key, id);
        settings_.sync();
        restrictPermissions();
    }
    return id;
}

int Settings::nextAnalyticsSession()
{
    const QString key = QStringLiteral("analytics/sessionCount");
    const int session = settings_.value(key, 0).toInt() + 1;
    settings_.setValue(key, session);
    settings_.sync();
    restrictPermissions();
    return session;
}

void Settings::setDownloadDirectory(const QString& path)
{
    // Only a folder the user actually chose is stored: saving the default
    // too would pin it, and it would stop following the XDG music folder.
    const QString cleaned = QDir::cleanPath(path.trimmed());
    if (path.trimmed().isEmpty() || cleaned == QDir::cleanPath(defaultDownloadDirectory()))
        settings_.remove(QStringLiteral("download/directory"));
    else
        settings_.setValue(QStringLiteral("download/directory"), cleaned);
}

Settings::DownloadLayout Settings::downloadLayout() const
{
    const QString name = settings_.value(QStringLiteral("download/layout")).toString();
    for (const auto& [layout, layoutName] : kDownloadLayoutNames) {
        if (name == QLatin1String(layoutName))
            return layout;
    }
    return DownloadLayout::Flat;
}

void Settings::setDownloadLayout(DownloadLayout layout)
{
    for (const auto& [candidate, name] : kDownloadLayoutNames) {
        if (candidate == layout)
            settings_.setValue(QStringLiteral("download/layout"), QString::fromLatin1(name));
    }
}

QStringList Settings::disabledSources() const
{
    return settings_.value(QStringLiteral("sources/disabled")).toStringList();
}

void Settings::setDisabledSources(const QStringList& ids)
{
    if (ids.isEmpty())
        settings_.remove(QStringLiteral("sources/disabled"));
    else
        settings_.setValue(QStringLiteral("sources/disabled"), ids);
}

QStringList Settings::disabledSearchSources() const
{
    return settings_.value(QStringLiteral("search/disabledSources")).toStringList();
}

void Settings::setDisabledSearchSources(const QStringList& ids)
{
    if (ids.isEmpty())
        settings_.remove(QStringLiteral("search/disabledSources"));
    else
        settings_.setValue(QStringLiteral("search/disabledSources"), ids);
}

std::optional<QStringList> Settings::favorites(const QString& sourceId) const
{
    const QString key = QStringLiteral("favorites/") + sourceId;
    if (!settings_.contains(key))
        return std::nullopt;
    return settings_.value(key).toStringList();
}

void Settings::setFavorites(const QString& sourceId, const QStringList& playlistIds)
{
    settings_.setValue(QStringLiteral("favorites/") + sourceId, playlistIds);
}

bool Settings::hiddenFavoriteHintShown() const
{
    return settings_.value(QStringLiteral("hints/hiddenFavorite")).toBool();
}

void Settings::setHiddenFavoriteHintShown() { settings_.setValue(QStringLiteral("hints/hiddenFavorite"), true); }

int Settings::starPromptUsageDays() const { return settings_.value(QStringLiteral("starPrompt/usageDays")).toInt(); }

QDate Settings::starPromptLastUsageDay() const
{
    return QDate::fromString(settings_.value(QStringLiteral("starPrompt/lastUsageDay")).toString(), Qt::ISODate);
}

void Settings::setStarPromptUsage(int days, QDate lastDay)
{
    settings_.setValue(QStringLiteral("starPrompt/usageDays"), days);
    settings_.setValue(QStringLiteral("starPrompt/lastUsageDay"), lastDay.toString(Qt::ISODate));
}

bool Settings::starPromptDone() const { return settings_.value(QStringLiteral("starPrompt/done")).toBool(); }

void Settings::setStarPromptDone() { settings_.setValue(QStringLiteral("starPrompt/done"), true); }

std::optional<bool> Settings::introductionSeen() const
{
    const QVariant seen = settings_.value(QStringLiteral("introduction/seen"));
    return seen.isValid() ? std::optional(seen.toBool()) : std::nullopt;
}

void Settings::setIntroductionSeen(bool seen) { settings_.setValue(QStringLiteral("introduction/seen"), seen); }

QList<ProxyConfig> Settings::proxies() const
{
    QList<ProxyConfig> result;
    auto& settings = const_cast<QSettings&>(settings_); // beginReadArray() isn't const
    const int count = settings.beginReadArray(QStringLiteral("proxies"));
    for (int i = 0; i < count; ++i) {
        settings.setArrayIndex(i);
        ProxyConfig proxy;
        proxy.id = settings.value(QStringLiteral("id")).toString();
        proxy.name = settings.value(QStringLiteral("name")).toString();
        proxy.type = settings.value(QStringLiteral("type")).toString() == QLatin1String("socks5")
            ? ProxyConfig::Type::Socks5
            : ProxyConfig::Type::Http;
        proxy.host = settings.value(QStringLiteral("host")).toString();
        proxy.port = settings.value(QStringLiteral("port")).toInt();
        proxy.username = settings.value(QStringLiteral("username")).toString();
        proxy.password = settings.value(QStringLiteral("password")).toString();
        if (!proxy.id.isEmpty())
            result.append(proxy);
    }
    settings.endArray();
    return result;
}

void Settings::setProxies(const QList<ProxyConfig>& proxies)
{
    settings_.remove(QStringLiteral("proxies"));
    settings_.beginWriteArray(QStringLiteral("proxies"), int(proxies.size()));
    for (int i = 0; i < proxies.size(); ++i) {
        const ProxyConfig& proxy = proxies[i];
        settings_.setArrayIndex(i);
        settings_.setValue(QStringLiteral("id"), proxy.id);
        settings_.setValue(QStringLiteral("name"), proxy.name);
        settings_.setValue(QStringLiteral("type"),
            proxy.type == ProxyConfig::Type::Socks5 ? QStringLiteral("socks5") : QStringLiteral("http"));
        settings_.setValue(QStringLiteral("host"), proxy.host);
        settings_.setValue(QStringLiteral("port"), proxy.port);
        settings_.setValue(QStringLiteral("username"), proxy.username);
        settings_.setValue(QStringLiteral("password"), proxy.password);
    }
    settings_.endArray();
    settings_.sync();
    restrictPermissions();
}

QString Settings::sourceConnection(const QString& sourceId) const
{
    return settings_.value(QStringLiteral("sources/%1/connection").arg(sourceId), QLatin1String(kSystemConnection))
        .toString();
}

int Settings::sourceRadioRepeatGap(const QString& sourceId) const
{
    return qBound(0,
        settings_.value(QStringLiteral("sources/%1/radioRepeatGap").arg(sourceId), kDefaultRadioRepeatGap).toInt(),
        kMaxRadioRepeatGap);
}

void Settings::setSourceRadioRepeatGap(const QString& sourceId, int tracks)
{
    const QString key = QStringLiteral("sources/%1/radioRepeatGap").arg(sourceId);
    tracks = qBound(0, tracks, kMaxRadioRepeatGap);
    if (tracks == kDefaultRadioRepeatGap)
        settings_.remove(key);
    else
        settings_.setValue(key, tracks);
}

int Settings::sourceRadioRepeatDays(const QString& sourceId) const
{
    return qBound(
        0, settings_.value(QStringLiteral("sources/%1/radioRepeatDays").arg(sourceId), 0).toInt(), kMaxRadioRepeatDays);
}

void Settings::setSourceRadioRepeatDays(const QString& sourceId, int days)
{
    const QString key = QStringLiteral("sources/%1/radioRepeatDays").arg(sourceId);
    days = qBound(0, days, kMaxRadioRepeatDays);
    if (days == 0)
        settings_.remove(key);
    else
        settings_.setValue(key, days);
}

int Settings::sourceDownloadConnections(const QString& sourceId) const
{
    return qBound(0, settings_.value(QStringLiteral("sources/%1/downloadConnections").arg(sourceId), 0).toInt(),
        kMaxDownloadConnections);
}

void Settings::setSourceDownloadConnections(const QString& sourceId, int connections)
{
    const QString key = QStringLiteral("sources/%1/downloadConnections").arg(sourceId);
    connections = qBound(0, connections, kMaxDownloadConnections);
    if (connections == 0)
        settings_.remove(key);
    else
        settings_.setValue(key, connections);
}

int Settings::sourceStartTimeout(const QString& sourceId) const
{
    return qBound(kMinStartTimeout,
        settings_.value(QStringLiteral("sources/%1/startTimeout").arg(sourceId), kDefaultStartTimeout).toInt(),
        kMaxStartTimeout);
}

void Settings::setSourceStartTimeout(const QString& sourceId, int seconds)
{
    const QString key = QStringLiteral("sources/%1/startTimeout").arg(sourceId);
    seconds = qBound(kMinStartTimeout, seconds, kMaxStartTimeout);
    if (seconds == kDefaultStartTimeout)
        settings_.remove(key);
    else
        settings_.setValue(key, seconds);
}

void Settings::setSourceConnection(const QString& sourceId, const QString& connection)
{
    const QString key = QStringLiteral("sources/%1/connection").arg(sourceId);
    if (connection == QLatin1String(kSystemConnection))
        settings_.remove(key);
    else
        settings_.setValue(key, connection);
}

} // namespace Config
