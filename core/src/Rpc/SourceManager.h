#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>

#include <functional>
#include <optional>

#include "BackendManifest.h"
#include "HostMedia.h"
#include "RpcClient.h"

namespace Rpc {

// Owns one RpcClient per discovered backend manifest; restarts a crashed
// backend with backoff (2s/5s/10s, max 3 attempts) before giving up for the
// session, mirroring fronts/tui/cloudmus_tui/source_manager.py.
class SourceManager : public QObject {
    Q_OBJECT

public:
    explicit SourceManager(QObject* parent = nullptr);

    // Every backend manifest found (discoverManifests(), scanned once),
    // enabled or not.
    const QList<BackendManifest>& manifests();
    void discoverNewSources();

    // The environment each backend process gets (Net::backendEnvironment()
    // — its proxy); the front's own environment without one.
    void setEnvironmentProvider(std::function<QProcessEnvironment(const QString& sourceId)> provider)
    {
        environmentProvider_ = std::move(provider);
    }

    // The language backends answer in (docs/protocol.md §7.8): handed to
    // each one at spawn, and switched live on the running ones. A source's
    // settingsChanged() follows, so what the front lists from it is read
    // again in the new language.
    void setLocale(const QString& locale);
    const QString& locale() const { return locale_; }
    // What the front calls a source before it has answered: the manifest's
    // name in the current language.
    QString displayName(const BackendManifest& manifest) const { return manifest.displayName(locale_); }

    // The platform's media library, for sources with hostMedia: each gets
    // it before its sourceReady(), and again whenever it changes (then a
    // settingsChanged(), as what it lists changed). Its media/wanted goes
    // to it. Call before startAll(); none by default.
    void setHostMedia(HostMedia* media);
    HostMedia* hostMedia() const { return hostMedia_; }

    // Backends the user switched off: never spawned, and not restarted.
    // Call before startAll().
    void setDisabledIds(const QStringList& ids);
    bool isEnabled(const QString& sourceId) const { return !disabledIds_.contains(sourceId); }

    // Spawned only when asked for, startDeferred(): a process and its memory
    // saved for a source with nothing to do yet. Still announced by startAll().
    // Call before startAll().
    void setDeferredIds(const QStringList& ids);
    bool isDeferred(const QString& sourceId) const { return deferredIds_.contains(sourceId); }
    // No-op for one that isn't deferred.
    void startDeferred(const QString& sourceId);

    // What startAll() leaves the processes waiting for, so that what's already
    // known of the sources is on screen before they take the CPU. Their
    // announcement doesn't wait.
    void setSpawnDelay(int ms) { spawnDelayMs_ = ms; }

    // Announces every enabled backend, spawns it and starts its handshake.
    // Safe to call once at startup.
    void startAll();

    // Switches one backend on (spawned, with a fresh restart budget) or
    // off (shut down per docs/protocol.md §4.2; client() no longer returns
    // it) at runtime.
    void setEnabled(const QString& sourceId, bool enabled);

    // Its last start ended in sourceUnavailable() — rather than still
    // starting, or up and running.
    bool isUnavailable(const QString& sourceId) const { return unavailableIds_.contains(sourceId); }

    // Shuts a running backend down and spawns it again — for a setting it
    // only reads at startup (docs/protocol.md §7.7's restartRequired).
    void restart(const QString& sourceId);
    // A backend's own settings just changed (settings.update succeeded):
    // anything it lists may have too.
    void notifySettingsChanged(const QString& sourceId) { emit settingsChanged(sourceId); }

    // Known and enabled, but not answering yet: waiting to be spawned (or
    // deferred), or its handshake still under way. Not one that gave up.
    bool isStarting(const QString& sourceId);

    QList<RpcClient*> clients() const;
    RpcClient* client(const QString& sourceId) const;

    void shutdownAll();

signals:
    // A backend is being spawned by startAll() or setEnabled(); its
    // sourceReady()/sourceUnavailable() follows. Not emitted for crash
    // restarts — to the UI, that's still the same running source.
    void sourceStarting(const Rpc::BackendManifest& manifest);
    // setEnabled(false) took a backend down.
    void sourceStopped(const QString& sourceId);
    void settingsChanged(const QString& sourceId);
    // Emitted once a client's initialize handshake completes successfully.
    void sourceReady(RpcClient* client);
    // Emitted when a source is unavailable and has exhausted its restart
    // attempts for this session (or failed its very first start).
    void sourceUnavailable(const QString& manifestId, const QString& name, QStringList stderrTail);
    // A running backend's process went down on its own (it is restarted,
    // if any attempts are left).
    void sourceCrashed(const QString& sourceId);
    // HostMedia::permissionNeeded() changed.
    void mediaPermissionNeededChanged();
    // HostMedia::blockedVolume() changed.
    void mediaBlockedVolumeChanged();
    // HostMedia::volumeLeaving(), passed on.
    void mediaVolumeLeaving(const QString& path);
    // HostMedia::removalNeedsConsent(), passed on.
    void mediaRemovalNeedsConsent(const QStringList& uris);

private:
    void startOne(const BackendManifest& manifest);
    void spawnWaiting();
    void watch(RpcClient* client);
    void sendLibrary();

    friend Task<void> sendLibraryTo(SourceManager& manager, RpcClient* client, bool announce);

    static constexpr int kMaxRestartAttempts = 3;
    static constexpr int kRestartDelaysMs[3] = { 2000, 5000, 10000 };

    std::optional<QList<BackendManifest>> manifests_;
    std::function<QProcessEnvironment(const QString&)> environmentProvider_;
    QString locale_;
    HostMedia* hostMedia_ = nullptr;
    QSet<QString> disabledIds_;
    QSet<QString> deferredIds_;
    int spawnDelayMs_ = 0;
    QSet<QString> unavailableIds_;
    QHash<QString, RpcClient*> clientsById_;
    QHash<QString, int> restartAttempts_;
};

} // namespace Rpc
