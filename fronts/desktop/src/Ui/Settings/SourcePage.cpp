#include "Settings/SourcePage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include "CapabilityTags.h"
#include "RpcMethods.h"
#include "Settings.h"
#include "Settings/RestartRequests.h"
#include "Settings/SettingsForm.h"
#include "SourceManager.h"
#include "SourceSettings.h"
#include "Spacing.h"
#include "ToastNotifier.h"
#include "Typography.h"

namespace Ui::Settings {

namespace {

QLabel* makeHint(const QString& text, QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    label->setProperty("hint", true);
    label->setFont(Theme::font(Theme::TextStyle::BodySecondary));
    label->setWordWrap(true);
    return label;
}

// As the titles of the source's own groups (SettingsForm).
QLabel* makeTitle(const QString& text, QWidget* parent)
{
    auto* label = new QLabel(text.toUpper(), parent);
    label->setProperty("hint", true);
    label->setFont(Theme::font(Theme::TextStyle::LabelUpper));
    label->setContentsMargins(0, Theme::Spacing::space3, 0, 0);
    return label;
}

} // namespace

SourcePage::SourcePage(Config::Settings& settings, Rpc::SourceManager& sourceManager,
    ViewModel::SourceSettings& sourceSettings, ToastNotifier& toasts,
    RestartRequests& restarts, Rpc::BackendManifest manifest, QObject* parent)
    : Page(parent)
    , settings_(settings)
    , sourceManager_(sourceManager)
    , sourceSettings_(sourceSettings)
    , toasts_(toasts)
    , restarts_(restarts)
    , proxyChoices_(settings.proxies())
    , manifest_(std::move(manifest))
{
}

QString SourcePage::title() const { return sourceManager_.displayName(manifest_); }
QString SourcePage::sidebarSection() const { return tr("Sources"); }

QWidget* SourcePage::createWidget(QWidget* parent)
{
    auto* widget = new QWidget(parent);
    widget_ = widget;

    descriptionLabel_ = makeHint(QString(), widget);

    enabledCheck_ = new QCheckBox(tr("Enabled"), widget);
    enabledCheck_->setFont(Theme::font(Theme::TextStyle::Body));
    enabledCheck_->setChecked(sourceManager_.isEnabled(manifest_.id));
    connect(enabledCheck_, &QCheckBox::toggled, this, &Page::dirtyChanged);

    offHint_ = makeHint(QString(), widget);

    connectionCombo_ = new QComboBox(widget);
    connectionCombo_->setAccessibleName(tr("Connection"));
    connectionCombo_->setFont(Theme::font(Theme::TextStyle::Body));
    // See DownloadsPage: only a QStyledItemDelegate honors the ::item QSS.
    connectionCombo_->setItemDelegate(new QStyledItemDelegate(connectionCombo_));
    connectionHint_ = makeHint(QString(), widget);
    rebuildConnectionChoices();
    connect(connectionCombo_, &QComboBox::currentIndexChanged, this, [this]() {
        connectionOrphaned_ = false;
        updateConnectionHint();
        emit dirtyChanged();
    });
    // A widget, not a bare layout: refresh() hides it for a source that
    // doesn't use the network.
    connectionRow_ = new QWidget(widget);
    auto* connectionLayout = new QHBoxLayout(connectionRow_);
    connectionLayout->setContentsMargins(0, 0, 0, 0);
    connectionLayout->setSpacing(Theme::Spacing::space3);
    connectionLayout->addWidget(connectionCombo_, 1);

    // Hidden by refresh() for a source without a radio.
    repeatGapRow_ = new QWidget(widget);
    repeatGapSpin_ = new QSpinBox(repeatGapRow_);
    repeatGapSpin_->setFont(Theme::font(Theme::TextStyle::Body));
    repeatGapSpin_->setRange(0, Config::Settings::kMaxRadioRepeatGap);
    repeatGapSpin_->setValue(settings_.sourceRadioRepeatGap(manifest_.id));
    connect(repeatGapSpin_, &QSpinBox::valueChanged, this, &Page::dirtyChanged);
    auto* repeatGapLayout = new QHBoxLayout(repeatGapRow_);
    repeatGapLayout->setContentsMargins(0, 0, 0, 0);
    repeatGapLayout->setSpacing(Theme::Spacing::space3);
    auto* repeatGapLabel = new QLabel(tr("Tracks before a repeat"), repeatGapRow_);
    repeatGapLabel->setFont(Theme::font(Theme::TextStyle::Body));
    repeatGapLayout->addWidget(repeatGapLabel);
    repeatGapLayout->addWidget(repeatGapSpin_);
    repeatDaysSpin_ = new QSpinBox(repeatGapRow_);
    repeatDaysSpin_->setFont(Theme::font(Theme::TextStyle::Body));
    repeatDaysSpin_->setRange(0, Config::Settings::kMaxRadioRepeatDays);
    repeatDaysSpin_->setSpecialValueText(tr("Off"));
    repeatDaysSpin_->setValue(settings_.sourceRadioRepeatDays(manifest_.id));
    connect(repeatDaysSpin_, &QSpinBox::valueChanged, this, &Page::dirtyChanged);
    auto* repeatDaysLabel = new QLabel(tr("Or days"), repeatGapRow_);
    repeatDaysLabel->setFont(Theme::font(Theme::TextStyle::Body));
    repeatGapLayout->addWidget(repeatDaysLabel);
    repeatGapLayout->addWidget(repeatDaysSpin_);
    repeatGapLayout->addStretch(1);
    repeatGapHint_ = makeHint(tr("Recently played tracks stay out of the radio."),
        widget);

    connectionsRow_ = new QWidget(widget);
    connectionsSpin_ = new QSpinBox(connectionsRow_);
    connectionsSpin_->setFont(Theme::font(Theme::TextStyle::Body));
    connectionsSpin_->setRange(0, Config::Settings::kMaxDownloadConnections);
    connectionsSpin_->setSpecialValueText(tr("Auto"));
    connectionsSpin_->setValue(settings_.sourceDownloadConnections(manifest_.id));
    connect(connectionsSpin_, &QSpinBox::valueChanged, this, &Page::dirtyChanged);
    auto* connectionsLayout = new QHBoxLayout(connectionsRow_);
    connectionsLayout->setContentsMargins(0, 0, 0, 0);
    connectionsLayout->setSpacing(Theme::Spacing::space3);
    auto* connectionsLabel = new QLabel(tr("Connections"), connectionsRow_);
    connectionsLabel->setFont(Theme::font(Theme::TextStyle::Body));
    connectionsLayout->addWidget(connectionsLabel);
    connectionsLayout->addWidget(connectionsSpin_);
    connectionsLayout->addStretch(1);
    connectionsHint_ = makeHint(tr("Several connections can speed up downloads."),
        widget);

    startTimeoutRow_ = new QWidget(widget);
    startTimeoutSpin_ = new QSpinBox(startTimeoutRow_);
    startTimeoutSpin_->setFont(Theme::font(Theme::TextStyle::Body));
    startTimeoutSpin_->setRange(Config::Settings::kMinStartTimeout, Config::Settings::kMaxStartTimeout);
    //: Seconds, after a number: "20 s"
    startTimeoutSpin_->setSuffix(QLatin1Char(' ') + tr("s"));
    startTimeoutSpin_->setValue(settings_.sourceStartTimeout(manifest_.id));
    connect(startTimeoutSpin_, &QSpinBox::valueChanged, this, &Page::dirtyChanged);
    auto* startTimeoutLayout = new QHBoxLayout(startTimeoutRow_);
    startTimeoutLayout->setContentsMargins(0, 0, 0, 0);
    startTimeoutLayout->setSpacing(Theme::Spacing::space3);
    auto* startTimeoutLabel = new QLabel(tr("Timeout"), startTimeoutRow_);
    startTimeoutLabel->setFont(Theme::font(Theme::TextStyle::Body));
    startTimeoutLayout->addWidget(startTimeoutLabel);
    startTimeoutLayout->addWidget(startTimeoutSpin_);
    startTimeoutLayout->addStretch(1);
    startTimeoutHint_ = makeHint(tr("How long to wait for a track to start."),
        widget);

    capabilityTags_ = new CapabilityTags(widget);
    capabilitiesTitle_ = makeTitle(tr("Capabilities"), widget);
    connectionTitle_ = makeTitle(tr("Connection"), widget);
    radioTitle_ = makeTitle(tr("Radio"), widget);
    downloadingTitle_ = makeTitle(tr("Downloads"), widget);
    startingTitle_ = makeTitle(tr("Starting"), widget);

    settingsSection_ = new QWidget(widget);
    settingsHint_ = makeHint(QString(), settingsSection_);
    auto* settingsLayout = new QVBoxLayout(settingsSection_);
    settingsLayout->setContentsMargins(0, Theme::Spacing::space3, 0, 0);
    settingsLayout->setSpacing(Theme::Spacing::space2);
    settingsLayout->addWidget(settingsHint_);
    settingsSection_->hide();

    auto* layout = new QVBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(Theme::Spacing::space2);
    layout->addWidget(enabledCheck_);
    layout->addWidget(offHint_);
    layout->addWidget(descriptionLabel_);
    layout->addWidget(capabilitiesTitle_);
    layout->addWidget(capabilityTags_);
    layout->addWidget(connectionTitle_);
    layout->addWidget(connectionRow_);
    layout->addWidget(connectionHint_);
    layout->addWidget(radioTitle_);
    layout->addWidget(repeatGapHint_);
    layout->addWidget(repeatGapRow_);
    layout->addWidget(downloadingTitle_);
    layout->addWidget(connectionsRow_);
    layout->addWidget(connectionsHint_);
    layout->addWidget(startingTitle_);
    layout->addWidget(startTimeoutRow_);
    layout->addWidget(startTimeoutHint_);
    layout->addWidget(settingsSection_);

    const auto refreshIfOurs = [this](const QString& sourceId) {
        if (sourceId == manifest_.id)
            refresh();
    };
    connect(&sourceManager_, &Rpc::SourceManager::sourceStarting, widget,
        [refreshIfOurs](const Rpc::BackendManifest& manifest) { refreshIfOurs(manifest.id); });
    connect(&sourceManager_, &Rpc::SourceManager::sourceReady, widget,
        [refreshIfOurs](Rpc::RpcClient* client) { refreshIfOurs(client->sourceId()); });
    connect(&sourceManager_, &Rpc::SourceManager::sourceStopped, widget, refreshIfOurs);
    connect(&sourceManager_, &Rpc::SourceManager::sourceUnavailable, widget,
        [refreshIfOurs](const QString& manifestId, const QString&, const QStringList&) { refreshIfOurs(manifestId); });
    refresh();
    return widget;
}

void SourcePage::refresh()
{
    const Rpc::RpcClient* client = sourceManager_.client(manifest_.id);
    const ViewModel::SourceSettings::Facts facts = sourceSettings_.facts(manifest_.id);
    const bool running = facts.running;

    descriptionLabel_->setText(facts.description);
    descriptionLabel_->setVisible(running && !facts.description.isEmpty());

    capabilityTags_->setCapabilities(facts.capabilities);
    capabilitiesTitle_->setVisible(!capabilityTags_->isEmpty());
    capabilityTags_->setVisible(!capabilityTags_->isEmpty());

    QString offText;
    if (!sourceManager_.isEnabled(manifest_.id))
        offText = tr("A switched-off source isn't shown.");
    else if (!running)
        offText = sourceManager_.isUnavailable(manifest_.id) ? tr("The source couldn't be started.") : tr("Starting…");
    offHint_->setText(offText);
    offHint_->setVisible(!offText.isEmpty());

    // Not yet known while the source is starting: shown until it says so.
    usesNetwork_ = facts.usesNetwork;
    connectionTitle_->setVisible(usesNetwork_);
    connectionRow_->setVisible(usesNetwork_);
    updateConnectionHint();

    radioTitle_->setVisible(facts.hasRadio);
    repeatGapRow_->setVisible(facts.hasRadio);
    repeatGapHint_->setVisible(facts.hasRadio);

    downloadingTitle_->setVisible(facts.downloadsStreams);
    connectionsRow_->setVisible(facts.downloadsStreams);
    connectionsHint_->setVisible(facts.downloadsStreams);

    startingTitle_->setVisible(facts.downloadsStreams);
    startTimeoutRow_->setVisible(facts.downloadsStreams);
    startTimeoutHint_->setVisible(facts.downloadsStreams);

    settingsSection_->setVisible(facts.hasSettings);
    if (facts.hasSettings && settingsClient_ != client) {
        settingsClient_ = client;
        loadSettingsAsync().detach();
    }

}

Rpc::Task<void> SourcePage::loadSettingsAsync()
{
    Rpc::RpcClient* client = sourceManager_.client(manifest_.id);
    if (client == nullptr)
        co_return;
    const QPointer<QWidget> alive = widget_;
    delete settingsForm_;
    settingsForm_ = nullptr;
    settingsHint_->setText(tr("Loading settings…"));
    settingsHint_->show();
    emit dirtyChanged();

    std::optional<SettingsDescription> description;
    QString failure;
    try {
        description = co_await sourceSettings_.describe(manifest_.id);
    } catch (const std::exception& e) {
        failure = QString::fromStdString(e.what());
    }
    // Gone, or superseded by a newer process's describe.
    if (!alive || settingsClient_ != client)
        co_return;
    if (!description) {
        settingsHint_->setText(tr("Couldn't load the settings: %1").arg(failure));
        co_return;
    }
    settingsHint_->hide();
    settingsForm_ = new SettingsForm(*description, settingsSection_);
    settingsSection_->layout()->addWidget(settingsForm_);
    connect(settingsForm_, &SettingsForm::changed, this, &Page::dirtyChanged);
}

void SourcePage::setProxyChoices(const QList<Config::ProxyConfig>& proxies)
{
    proxyChoices_ = proxies;
    if (connectionCombo_)
        rebuildConnectionChoices();
}

void SourcePage::rebuildConnectionChoices()
{
    // What's selected now, or on first fill what's saved.
    const QString saved = settings_.sourceConnection(manifest_.id);
    const QString wanted = connectionCombo_->count() > 0 ? selectedConnection() : saved;

    const QSignalBlocker blocker(connectionCombo_);
    connectionCombo_->clear();
    connectionCombo_->addItem(tr("System"), QLatin1String(Config::Settings::kSystemConnection));
    connectionCombo_->addItem(tr("Direct"), QLatin1String(Config::Settings::kDirectConnection));
    for (const Config::ProxyConfig& proxy : std::as_const(proxyChoices_))
        connectionCombo_->addItem(proxy.name.isEmpty() ? proxy.host : proxy.name, proxy.id);
    const int index = connectionCombo_->findData(wanted);
    connectionCombo_->setCurrentIndex(qMax(0, index));

    // Its proxy was removed (here, or since it was chosen): until that's
    // applied, say what it falls back to.
    // Sticks until the user picks something (a later refill no longer
    // "wants" the saved id — the combo already fell back to System).
    if (index < 0 && wanted == saved)
        connectionOrphaned_ = true;
    updateConnectionHint();
    emit dirtyChanged();
}

void SourcePage::updateConnectionHint()
{
    QString text;
    if (connectionOrphaned_)
        text = tr("The proxy was removed: using the system connection.");
    else if (selectedConnection() == QLatin1String(Config::Settings::kSystemConnection))
        text = tr("Uses the system proxy, if any.");
    connectionHint_->setText(text);
    connectionHint_->setVisible(usesNetwork_ && !text.isEmpty());
}

QString SourcePage::selectedConnection() const { return connectionCombo_->currentData().toString(); }

bool SourcePage::isDirty() const
{
    // Asked while createWidget() is still at it, too (filling the
    // Connection choices says dirtyChanged()).
    if (!enabledCheck_ || !repeatGapSpin_ || !repeatDaysSpin_ || !connectionsSpin_ || !startTimeoutSpin_)
        return false;
    return enabledCheck_->isChecked() != sourceManager_.isEnabled(manifest_.id)
        || selectedConnection() != settings_.sourceConnection(manifest_.id)
        || repeatGapSpin_->value() != settings_.sourceRadioRepeatGap(manifest_.id)
        || repeatDaysSpin_->value() != settings_.sourceRadioRepeatDays(manifest_.id)
        || connectionsSpin_->value() != settings_.sourceDownloadConnections(manifest_.id)
        || startTimeoutSpin_->value() != settings_.sourceStartTimeout(manifest_.id)
        || (settingsForm_ != nullptr && settingsForm_->isDirty());
}

Rpc::Task<bool> SourcePage::apply()
{
    if (!isDirty())
        co_return true;

    // The source's own settings first — while it's still running, should
    // "Enabled" be switching it off in the same apply pass.
    Rpc::RpcClient* client = sourceManager_.client(manifest_.id);
    if (settingsForm_ != nullptr && settingsForm_->isDirty() && client != nullptr && client->available()) {
        const QPointer<QWidget> alive = widget_;
        const QMap<QString, QJsonValue> values = settingsForm_->changedValues();
        settingsForm_->showError(QString(), QString());
        const std::optional<ViewModel::SourceSettings::UpdateFailure> failure
            = co_await sourceSettings_.update(manifest_.id, values);
        if (!alive)
            co_return false;
        if (failure) {
            settingsForm_->showError(failure->key, failure->message);
            toasts_.showError(tr("%1: %2").arg(sourceManager_.displayName(manifest_), failure->message));
            co_return false;
        }
        settingsForm_->markApplied(values);
        if (settingsForm_->needsRestart(values.keys()))
            restarts_.sourceIds.insert(manifest_.id);
        else
            sourceManager_.notifySettingsChanged(manifest_.id);
    }

    // Switching the source on further down starts a fresh process anyway.
    if (sourceSettings_.setConnection(manifest_.id, selectedConnection()))
        restarts_.sourceIds.insert(manifest_.id);

    // Read when a station is started: nothing to restart.
    settings_.setSourceRadioRepeatGap(manifest_.id, repeatGapSpin_->value());
    settings_.setSourceRadioRepeatDays(manifest_.id, repeatDaysSpin_->value());
    // Read when a track's download starts.
    settings_.setSourceDownloadConnections(manifest_.id, connectionsSpin_->value());
    // Read when a track starts.
    settings_.setSourceStartTimeout(manifest_.id, startTimeoutSpin_->value());

    if (enabledCheck_->isChecked() == sourceManager_.isEnabled(manifest_.id))
        co_return true;
    sourceSettings_.setEnabled(manifest_.id, enabledCheck_->isChecked());
    refresh();
    co_return true;
}

} // namespace Ui::Settings
