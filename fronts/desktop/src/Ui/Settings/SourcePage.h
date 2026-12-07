#pragma once

#include <QPointer>

#include "BackendManifest.h"
#include "Coro.h"
#include "Settings.h"
#include "Settings/Page.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;

namespace Config {
class Settings;
}

namespace ViewModel {
class SourceSettings;
}

namespace Rpc {
class RpcClient;
class SourceManager;
} // namespace Rpc

namespace Ui {
class CapabilityTags;
class ToastNotifier;
} // namespace Ui

namespace Ui::Settings {

class SettingsForm;
struct RestartRequests;

// One backend's settings, in the order of the mobile front's: whether it runs,
// what it can do, what every source has (the groups that concern it), then
// whatever it describes itself (settings.describe, as a SettingsForm). Signing
// in and out are on the source's own page in the main window. Stays current
// while shown: follows the source starting and stopping.
class SourcePage : public Page {
    Q_OBJECT

public:
    // `toasts`: the Settings dialog's own, so what this page reports shows
    // in the window the user is looking at.
    // `restarts`: where to leave "restart me" for once the whole apply
    // pass is done (a new connection only takes effect in a fresh process).
    SourcePage(Config::Settings& settings, Rpc::SourceManager& sourceManager, ViewModel::SourceSettings& sourceSettings,
        ToastNotifier& toasts, RestartRequests& restarts, Rpc::BackendManifest manifest, QObject* parent = nullptr);

    // The proxies Connection offers — NetworkPage's list as edited, saved
    // or not, so a proxy just added can be picked in the same go.
    void setProxyChoices(const QList<Config::ProxyConfig>& proxies);

    QString id() const override { return QStringLiteral("source:") + manifest_.id; }
    QString title() const override;
    QString iconPath() const override { return manifest_.iconPath; }
    QString logoPath() const override { return manifest_.logoPath; }
    QString sidebarSection() const override;
    int estimatedHeight() const override { return 200; }

    QWidget* createWidget(QWidget* parent) override;
    bool isDirty() const override;
    Rpc::Task<bool> apply() override;

private:
    // Repaints everything from the source's current state.
    void refresh();
    // Refills connectionCombo_ from proxyChoices_, keeping the selection
    // where it still exists.
    void rebuildConnectionChoices();
    QString selectedConnection() const;
    void updateConnectionHint();
    // Builds the form from settings.describe, for the source's current
    // process (once per process: a restarted one may describe itself anew).
    Rpc::Task<void> loadSettingsAsync();

    Config::Settings& settings_;
    Rpc::SourceManager& sourceManager_;
    ViewModel::SourceSettings& sourceSettings_;
    ToastNotifier& toasts_;
    RestartRequests& restarts_;
    const Rpc::BackendManifest manifest_;

    // Null until createWidget(), and again once the dialog is gone —
    // coroutines resuming after that must not touch anything.
    QPointer<QWidget> widget_;
    QLabel* descriptionLabel_ = nullptr;
    QCheckBox* enabledCheck_ = nullptr;
    QComboBox* connectionCombo_ = nullptr;
    QLabel* connectionHint_ = nullptr;
    QWidget* connectionRow_ = nullptr;
    bool usesNetwork_ = true;
    // For a source with a radio: how many of its lately played tracks the
    // radio keeps from coming again, and for how many days
    // (Settings::sourceRadioRepeatGap(), sourceRadioRepeatDays()).
    QWidget* repeatGapRow_ = nullptr;
    QSpinBox* repeatGapSpin_ = nullptr;
    QSpinBox* repeatDaysSpin_ = nullptr;
    QLabel* repeatGapHint_ = nullptr;
    QWidget* connectionsRow_ = nullptr;
    QSpinBox* connectionsSpin_ = nullptr;
    QLabel* connectionsHint_ = nullptr;
    // How long a track of the source may take to start
    // (Settings::sourceStartTimeout()).
    QWidget* startTimeoutRow_ = nullptr;
    QSpinBox* startTimeoutSpin_ = nullptr;
    QLabel* startTimeoutHint_ = nullptr;
    QList<Config::ProxyConfig> proxyChoices_;
    // The saved choice names a proxy no longer in proxyChoices_.
    bool connectionOrphaned_ = false;
    QLabel* offHint_ = nullptr;
    // A title over each of the groups, hidden along with it.
    QLabel* capabilitiesTitle_ = nullptr;
    CapabilityTags* capabilityTags_ = nullptr;
    QLabel* connectionTitle_ = nullptr;
    QLabel* radioTitle_ = nullptr;
    QLabel* downloadingTitle_ = nullptr;
    QLabel* startingTitle_ = nullptr;
    // Holds settingsForm_, or a "Loading…"/error line in its place.
    QWidget* settingsSection_ = nullptr;
    QLabel* settingsHint_ = nullptr;
    SettingsForm* settingsForm_ = nullptr;
    // The process settingsForm_ was described by.
    const Rpc::RpcClient* settingsClient_ = nullptr;
};

} // namespace Ui::Settings
