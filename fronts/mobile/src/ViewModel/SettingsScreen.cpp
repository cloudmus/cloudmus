#include "SettingsScreen.h"

#include <QLocale>
#include <QLoggingCategory>
#include <QPointer>
#include <QUuid>

#include <algorithm>

#include "FileUrl.h"
#include "Analytics.h"
#include "AuthStates.h"
#include "Caching.h"
#include "Core.h"
#include "Preload.h"
#include "SourceManager.h"
#include "SourceSettings.h"

namespace ViewModel {

namespace {

Q_LOGGING_CATEGORY(lcSettingsScreen, "cloudmus.mobile.settingsscreen")

const QString kSocks5 = QStringLiteral("socks5");

Config::ProxyConfig::Type proxyType(const QString& kind)
{
    return kind == kSocks5 ? Config::ProxyConfig::Type::Socks5 : Config::ProxyConfig::Type::Http;
}

} // namespace

SettingsScreen::SettingsScreen(App::Core& core, SourceSettings& sourceSettings, QObject* parent)
    : QObject(parent)
    , core_(core)
    , sourceSettings_(sourceSettings)
    , sourceRows_({ "sourceId", "name", "iconUrl", "status" })
    , proxyRows_({ "proxyId", "name", "title", "kind", "host", "port", "username", "password" })
{
    Preload& preload = core_.preload();
    connect(&preload, &Preload::settingsChanged, this, [this]() {
        emit playlistTracksChanged();
        emit radioTracksChanged();
    });
    Caching& caching = core_.caching();
    connect(&caching, &Caching::settingsChanged, this, [this]() {
        emit tracksMaxMbChanged();
        emit coversDiskMaxMbChanged();
        emit coversMemoryMbChanged();
        emit reserveMbChanged();
        // The shares of the limits moved with them.
        emit tracksUsedFractionChanged();
        emit coversDiskUsedFractionChanged();
    });
    connect(&caching, &Caching::tracksUsedChanged, this, &SettingsScreen::tracksUsedTextChanged);
    connect(&caching, &Caching::tracksUsedChanged, this, &SettingsScreen::tracksUsedFractionChanged);
    connect(&caching, &Caching::coversDiskUsedChanged, this, &SettingsScreen::coversDiskUsedTextChanged);
    connect(&caching, &Caching::coversDiskUsedChanged, this, &SettingsScreen::coversDiskUsedFractionChanged);
    connect(&caching, &Caching::diskFreeChanged, this, &SettingsScreen::diskFreeTextChanged);

    Rpc::SourceManager& manager = core_.sourceManager();
    connect(&manager, &Rpc::SourceManager::sourceStarting, this, [this]() { rebuildSources(); });
    connect(&manager, &Rpc::SourceManager::sourceStopped, this, [this]() { rebuildSources(); });
    connect(&manager, &Rpc::SourceManager::sourceReady, this, [this]() { rebuildSources(); });
    connect(&manager, &Rpc::SourceManager::mediaPermissionNeededChanged, this,
        &SettingsScreen::mediaPermissionNeededChanged);
    connect(&manager, &Rpc::SourceManager::mediaBlockedVolumeChanged, this, &SettingsScreen::blockedVolumeChanged);
    connect(&manager, &Rpc::SourceManager::mediaRemovalNeedsConsent, this, &SettingsScreen::mediaDeleteConsentNeeded);
    connect(&manager, &Rpc::SourceManager::sourceUnavailable, this, [this]() { rebuildSources(); });
    connect(&core_.authStates(), &Rpc::AuthStates::changed, this, [this]() { rebuildSources(); });
    // Texts the core builds itself are in the new language from the next
    // rebuild; these are the ones on the Settings page.
    connect(&core_.translator(), &I18n::Translator::languageChanged, this, [this]() {
        emit tracksUsedTextChanged();
        emit diskFreeTextChanged();
        emit coversDiskUsedTextChanged();
        rebuildSources();
    });
    rebuildSources();
    rebuildProxies();
}

int SettingsScreen::playlistTracks() const { return core_.preload().playlistTracks(); }

int SettingsScreen::radioTracks() const { return core_.preload().radioTracks(); }

int SettingsScreen::tracksMaxMb() const { return core_.caching().tracksMaxMb(); }

int SettingsScreen::coversDiskMaxMb() const { return core_.caching().coversDiskMaxMb(); }

int SettingsScreen::coversMemoryMb() const { return core_.caching().coversMemoryMb(); }

int SettingsScreen::coversMemoryMinMb() const { return Caching::kMinCoversMemoryMb; }

int SettingsScreen::coversMemoryMaxMb() const { return Caching::kMaxCoversMemoryMb; }

double SettingsScreen::nearlyFullFraction() const { return Caching::kNearlyFull; }

int SettingsScreen::reserveMb() const { return core_.caching().reserveMb(); }

QString SettingsScreen::diskFreeText() const
{
    const qint64 free = core_.caching().diskFreeBytes();
    return free < 0 ? QString() : QLocale().formattedDataSize(free);
}

QString SettingsScreen::tracksUsedText() const
{
    // The default locale follows the language (I18n::Translator).
    return QLocale().formattedDataSize(core_.caching().tracksUsedBytes());
}

double SettingsScreen::tracksUsedFraction() const { return core_.caching().tracksUsedFraction(); }

QString SettingsScreen::coversDiskUsedText() const
{
    // The default locale follows the language (I18n::Translator).
    return QLocale().formattedDataSize(core_.caching().coversDiskUsedBytes());
}

double SettingsScreen::coversDiskUsedFraction() const { return core_.caching().coversDiskUsedFraction(); }

bool SettingsScreen::analytics() const { return core_.settings().analyticsEnabled(); }

void SettingsScreen::setPlaylistTracks(int tracks) { core_.preload().setPlaylistTracks(tracks); }

void SettingsScreen::setRadioTracks(int tracks) { core_.preload().setRadioTracks(tracks); }

void SettingsScreen::setTracksMaxMb(int megabytes) { core_.caching().setTracksMaxMb(megabytes); }

void SettingsScreen::setCoversDiskMaxMb(int megabytes) { core_.caching().setCoversDiskMaxMb(megabytes); }

void SettingsScreen::setCoversMemoryMb(int megabytes) { core_.caching().setCoversMemoryMb(megabytes); }

void SettingsScreen::setReserveMb(int megabytes) { core_.caching().setReserveMb(megabytes); }

void SettingsScreen::clearTracks() { core_.caching().clearTracks(); }

void SettingsScreen::clearCovers() { core_.caching().clearCovers(); }

void SettingsScreen::refreshCachesUsage() { core_.caching().refreshUsage(); }

void SettingsScreen::setAnalytics(bool on)
{
    if (on == analytics())
        return;
    core_.analytics().setEnabled(on);
    emit analyticsChanged();
}

void SettingsScreen::testAnalytics()
{
    analyticsTestResult_.clear();
    emit analyticsTestResultChanged();
    QPointer<SettingsScreen> self(this);
    core_.analytics().sendTestEvent([self](const QString& result) {
        if (!self)
            return;
        self->analyticsTestResult_ = result;
        emit self->analyticsTestResultChanged();
    });
}

void SettingsScreen::crashNativeForTest()
{
    qCWarning(lcSettingsScreen) << "crashing on purpose (C++)";
    // A real fault, the way a bug makes one: through a pointer the compiler
    // can't prove is null.
    volatile int* nothing = nullptr;
    *nothing = 1;
}

void SettingsScreen::crashJavaForTest()
{
    if (javaCrashForTest)
        javaCrashForTest();
    else
        qCWarning(lcSettingsScreen) << "no Java here to crash";
}

bool SettingsScreen::mediaPermissionNeeded() const
{
    const Rpc::HostMedia* media = core_.sourceManager().hostMedia();
    return media != nullptr && media->permissionNeeded();
}

QString SettingsScreen::blockedVolume() const
{
    const Rpc::HostMedia* media = core_.sourceManager().hostMedia();
    const auto volume = media != nullptr ? media->blockedVolume() : std::nullopt;
    return volume ? volume->title : QString();
}

QString SettingsScreen::blockedVolumeReason() const
{
    const Rpc::HostMedia* media = core_.sourceManager().hostMedia();
    const auto volume = media != nullptr ? media->blockedVolume() : std::nullopt;
    if (!volume)
        return { };
    return volume->reason == Rpc::BlockedVolume::Reason::Permission ? QStringLiteral("permission")
                                                                    : QStringLiteral("system");
}

QString SettingsScreen::language() const { return core_.settings().language(); }

void SettingsScreen::setLanguage(const QString& code)
{
    if (code == language())
        return;
    core_.settings().setLanguage(code);
    core_.translator().setLanguage(code);
    emit languageChanged();
}

void SettingsScreen::setSystemLanguages(const QStringList& uiLanguages)
{
    core_.translator().setSystemLanguages(uiLanguages);
}

void SettingsScreen::saveProxy(const QString& proxyId, const QString& name, const QString& kind, const QString& host,
    int port, const QString& username, const QString& password)
{
    Config::ProxyConfig proxy { proxyId.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : proxyId,
        name.trimmed(), proxyType(kind), host.trimmed(), port, username, password };
    QList<Config::ProxyConfig> proxies = core_.settings().proxies();
    const auto it = std::find_if(
        proxies.begin(), proxies.end(), [&](const Config::ProxyConfig& other) { return other.id == proxy.id; });
    if (it != proxies.end())
        *it = proxy;
    else
        proxies.append(proxy);
    for (const QString& sourceId : sourceSettings_.saveProxies(proxies))
        core_.sourceManager().restart(sourceId);
    rebuildProxies();
}

void SettingsScreen::removeProxy(const QString& proxyId)
{
    QList<Config::ProxyConfig> proxies = core_.settings().proxies();
    proxies.removeIf([&](const Config::ProxyConfig& proxy) { return proxy.id == proxyId; });
    for (const QString& sourceId : sourceSettings_.saveProxies(proxies))
        core_.sourceManager().restart(sourceId);
    rebuildProxies();
}

void SettingsScreen::checkProxy(
    const QString& kind, const QString& host, int port, const QString& username, const QString& password)
{
    const int check = ++proxyCheck_;
    setProxyCheck(true, false, QString());
    SourceSettings::checkProxy({ QString(), QString(), proxyType(kind), host.trimmed(), port, username, password }, this,
        [this, check](const QString& error) {
            if (check == proxyCheck_)
                setProxyCheck(false, error.isEmpty(), error.isEmpty() ? tr("It works") : error);
        });
}

void SettingsScreen::forgetProxyCheck()
{
    ++proxyCheck_;
    setProxyCheck(false, false, QString());
}

void SettingsScreen::setProxyCheck(bool checking, bool ok, const QString& text)
{
    proxyChecking_ = checking;
    proxyCheckOk_ = ok;
    proxyCheckText_ = text;
    emit proxyCheckingChanged();
    emit proxyCheckOkChanged();
    emit proxyCheckTextChanged();
}

void SettingsScreen::rebuildSources()
{
    Rpc::SourceManager& manager = core_.sourceManager();
    QList<QVariantHash> rows;
    for (const Rpc::BackendManifest& manifest : manager.manifests()) {
        QString status;
        if (!manager.isEnabled(manifest.id))
            status = tr("Off");
        else if (manager.isUnavailable(manifest.id))
            status = tr("Couldn't be started");
        else if (core_.authStates().state(manifest.id).hasProblem)
            status = tr("Not signed in");
        rows.append({
            { QStringLiteral("sourceId"), manifest.id },
            { QStringLiteral("name"), manager.displayName(manifest) },
            { QStringLiteral("iconUrl"),
                fileUrl(manifest.iconPath) },
            { QStringLiteral("status"), status },
        });
    }
    sourceRows_.setRows(rows);
}

void SettingsScreen::rebuildProxies()
{
    QList<QVariantHash> rows;
    for (const Config::ProxyConfig& proxy : core_.settings().proxies()) {
        rows.append({
            { QStringLiteral("proxyId"), proxy.id },
            { QStringLiteral("name"), proxy.name },
            { QStringLiteral("title"), proxy.name.isEmpty() ? proxy.host : proxy.name },
            { QStringLiteral("kind"), proxy.type == Config::ProxyConfig::Type::Socks5 ? kSocks5 : QStringLiteral("http") },
            { QStringLiteral("host"), proxy.host },
            { QStringLiteral("port"), proxy.port },
            { QStringLiteral("username"), proxy.username },
            { QStringLiteral("password"), proxy.password },
        });
    }
    proxyRows_.setRows(rows);
}

} // namespace ViewModel
