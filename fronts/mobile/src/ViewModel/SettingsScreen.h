#pragma once

#include <QObject>
#include <functional>
#include <QString>
#include <QStringList>

#include "RowsModel.h"

namespace App {
class Core;
}

namespace ViewModel {

class SourceSettings;

// The Settings screen, what's on the page itself: preloading, caching, the
// sources to pick from, the proxies, statistics. Applied at once, there being no dialog to
// say OK in. Slots, plain types and a signal per property: on Android this is a
// replica. What these settings do is the shared view models'.
class SettingsScreen : public QObject {
    Q_OBJECT
    Q_PROPERTY(int playlistTracks READ playlistTracks NOTIFY playlistTracksChanged)
    Q_PROPERTY(int radioTracks READ radioTracks NOTIFY radioTracksChanged)
    // The caches' room, and how much of it is taken (ViewModel::Caching).
    Q_PROPERTY(int tracksMaxMb READ tracksMaxMb NOTIFY tracksMaxMbChanged)
    Q_PROPERTY(int coversDiskMaxMb READ coversDiskMaxMb NOTIFY coversDiskMaxMbChanged)
    Q_PROPERTY(int coversMemoryMb READ coversMemoryMb NOTIFY coversMemoryMbChanged)
    // The range the covers' memory is held to, ViewModel::Caching's own
    // bounds, so a view doesn't repeat them.
    Q_PROPERTY(int coversMemoryMinMb READ coversMemoryMinMb CONSTANT)
    Q_PROPERTY(int coversMemoryMaxMb READ coversMemoryMaxMb CONSTANT)
    // The share of a usage bar past which a view shows it as nearly full:
    // ViewModel::Caching::kNearlyFull.
    Q_PROPERTY(double nearlyFullFraction READ nearlyFullFraction CONSTANT)
    // How much of the disk is kept free (ViewModel::Caching::reserveMb()).
    Q_PROPERTY(int reserveMb READ reserveMb NOTIFY reserveMbChanged)
    // Free on the disk now, ready to show; empty if it can't be told.
    Q_PROPERTY(QString diskFreeText READ diskFreeText NOTIFY diskFreeTextChanged)
    Q_PROPERTY(double tracksUsedFraction READ tracksUsedFraction NOTIFY tracksUsedFractionChanged)
    Q_PROPERTY(QString tracksUsedText READ tracksUsedText NOTIFY tracksUsedTextChanged)
    Q_PROPERTY(double coversDiskUsedFraction READ coversDiskUsedFraction NOTIFY coversDiskUsedFractionChanged)
    Q_PROPERTY(QString coversDiskUsedText READ coversDiskUsedText NOTIFY coversDiskUsedTextChanged)
    Q_PROPERTY(bool analytics READ analytics NOTIFY analyticsChanged)
    // How the last "test analytics event" of Developer tools went; empty
    // before one, and while one is on its way.
    Q_PROPERTY(QString analyticsTestResult READ analyticsTestResult NOTIFY analyticsTestResultChanged)
    // The language setting: a code from I18n::supportedLanguages(), empty for
    // "follow the system".
    Q_PROPERTY(QString language READ language NOTIFY languageChanged)
    // How the last check of a proxy went.
    Q_PROPERTY(bool proxyChecking READ proxyChecking NOTIFY proxyCheckingChanged)
    Q_PROPERTY(bool proxyCheckOk READ proxyCheckOk NOTIFY proxyCheckOkChanged)
    Q_PROPERTY(QString proxyCheckText READ proxyCheckText NOTIFY proxyCheckTextChanged)
    // A source wants all the device's music, and the system's permission to
    // read it is still to be given (Rpc::HostMedia::permissionNeeded()).
    Q_PROPERTY(bool mediaPermissionNeeded READ mediaPermissionNeeded NOTIFY mediaPermissionNeededChanged)
    // A USB drive or a card that's plugged in and can't be read
    // (Rpc::HostMedia::blockedVolume()): its name, "" with none; and why:
    // "permission" or "system". Set anew each time it's plugged in.
    Q_PROPERTY(QString blockedVolume READ blockedVolume NOTIFY blockedVolumeChanged)
    Q_PROPERTY(QString blockedVolumeReason READ blockedVolumeReason NOTIFY blockedVolumeChanged)

public:
    SettingsScreen(App::Core& core, SourceSettings& sourceSettings, QObject* parent = nullptr);

    RowsModel& sourceRows() { return sourceRows_; }
    RowsModel& proxyRows() { return proxyRows_; }

    // The platform's part of crashJavaForTest(): Android's, set by the
    // service. Without it the slot only says so in the log.
    std::function<void()> javaCrashForTest;

    int playlistTracks() const;
    int radioTracks() const;
    int tracksMaxMb() const;
    int coversDiskMaxMb() const;
    int coversMemoryMb() const;
    // ViewModel::Caching::kMinCoversMemoryMb / kMaxCoversMemoryMb.
    int coversMemoryMinMb() const;
    int coversMemoryMaxMb() const;
    // ViewModel::Caching::kNearlyFull.
    double nearlyFullFraction() const;
    int reserveMb() const;
    QString diskFreeText() const;
    QString tracksUsedText() const;
    // Of the disk space set aside for tracks, 0..1.
    double tracksUsedFraction() const;
    // What the covers take on the disk, ready to show.
    QString coversDiskUsedText() const;
    // Of the disk space set aside for covers, 0..1.
    double coversDiskUsedFraction() const;
    bool analytics() const;
    QString analyticsTestResult() const { return analyticsTestResult_; }
    QString language() const;
    bool proxyChecking() const { return proxyChecking_; }
    bool proxyCheckOk() const { return proxyCheckOk_; }
    QString proxyCheckText() const { return proxyCheckText_; }
    bool mediaPermissionNeeded() const;
    QString blockedVolume() const;
    QString blockedVolumeReason() const;

public slots:
    void setPlaylistTracks(int tracks);
    void setRadioTracks(int tracks);
    void setTracksMaxMb(int megabytes);
    void setCoversDiskMaxMb(int megabytes);
    void setCoversMemoryMb(int megabytes);
    void setReserveMb(int megabytes);
    void clearTracks();
    void clearCovers();
    // What the covers take on the disk is walked on demand: the Settings
    // page asks for it as it opens.
    void refreshCachesUsage();
    void setAnalytics(bool on);
    // Developer tools: one event to GA4's DebugView, and what came of it.
    void testAnalytics();
    // Developer tools: crashes of this (the core's) process, to see what the
    // crash reports make of them: a real SIGSEGV, and an exception in Java.
    void crashNativeForTest();
    void crashJavaForTest();
    // `code` empty: follow the system.
    void setLanguage(const QString& code);
    // What "the system's language" is for the core, which can't tell on
    // Android: the UI process says (QLocale::uiLanguages()).
    void setSystemLanguages(const QStringList& uiLanguages);
    // `proxyId` empty: a new one. `kind`: "http" or "socks5".
    void saveProxy(const QString& proxyId, const QString& name, const QString& kind, const QString& host, int port,
        const QString& username, const QString& password);
    void removeProxy(const QString& proxyId);
    void checkProxy(const QString& kind, const QString& host, int port, const QString& username, const QString& password);
    void forgetProxyCheck();

signals:
    void playlistTracksChanged();
    void radioTracksChanged();
    void tracksMaxMbChanged();
    void coversDiskMaxMbChanged();
    void coversMemoryMbChanged();
    void reserveMbChanged();
    void diskFreeTextChanged();
    void tracksUsedTextChanged();
    void tracksUsedFractionChanged();
    void coversDiskUsedTextChanged();
    void coversDiskUsedFractionChanged();
    void analyticsChanged();
    void analyticsTestResultChanged();
    void languageChanged();
    void proxyCheckingChanged();
    void mediaPermissionNeededChanged();
    void blockedVolumeChanged();
    // Other apps' tracks to delete: the UI has the system ask the user
    // (Rpc::HostMedia::removalNeedsConsent()).
    void mediaDeleteConsentNeeded(const QStringList& uris);
    void proxyCheckOkChanged();
    void proxyCheckTextChanged();

private:
    void rebuildSources();
    void rebuildProxies();
    void setProxyCheck(bool checking, bool ok, const QString& text);

    App::Core& core_;
    SourceSettings& sourceSettings_;
    RowsModel sourceRows_;
    RowsModel proxyRows_;
    QString analyticsTestResult_;
    bool proxyChecking_ = false;
    bool proxyCheckOk_ = false;
    QString proxyCheckText_;
    // Which check is the last one: an earlier answer says nothing any more.
    int proxyCheck_ = 0;
};

} // namespace ViewModel
