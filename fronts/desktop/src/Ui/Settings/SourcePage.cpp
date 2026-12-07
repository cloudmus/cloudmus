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

#include "AuthCard.h"
#include "AuthStates.h"
#include "BrowserSignIn.h"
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

QPushButton* makeButton(const QString& text, QWidget* parent)
{
    auto* button = new QPushButton(text, parent);
    button->setProperty("variant", "secondary");
    button->setFont(Theme::font(Theme::TextStyle::Button));
    button->hide();
    return button;
}

} // namespace

SourcePage::SourcePage(Config::Settings& settings, Rpc::SourceManager& sourceManager,
    ViewModel::SourceSettings& sourceSettings, Rpc::AuthStates& authStates, ToastNotifier& toasts,
    RestartRequests& restarts, Rpc::BackendManifest manifest, QObject* parent)
    : Page(parent)
    , settings_(settings)
    , sourceManager_(sourceManager)
    , sourceSettings_(sourceSettings)
    , authStates_(authStates)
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
    auto* connectionLabel = new QLabel(tr("Connection:"), connectionRow_);
    connectionLabel->setFont(Theme::font(Theme::TextStyle::Body));
    connectionLayout->addWidget(connectionLabel);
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
    auto* repeatGapLabel = new QLabel(tr("Radio: tracks before a repeat:"), repeatGapRow_);
    repeatGapLabel->setFont(Theme::font(Theme::TextStyle::Body));
    repeatGapLayout->addWidget(repeatGapLabel);
    repeatGapLayout->addWidget(repeatGapSpin_);
    repeatDaysSpin_ = new QSpinBox(repeatGapRow_);
    repeatDaysSpin_->setFont(Theme::font(Theme::TextStyle::Body));
    repeatDaysSpin_->setRange(0, Config::Settings::kMaxRadioRepeatDays);
    repeatDaysSpin_->setSpecialValueText(tr("Off"));
    repeatDaysSpin_->setValue(settings_.sourceRadioRepeatDays(manifest_.id));
    connect(repeatDaysSpin_, &QSpinBox::valueChanged, this, &Page::dirtyChanged);
    auto* repeatDaysLabel = new QLabel(tr("or days:"), repeatGapRow_);
    repeatDaysLabel->setFont(Theme::font(Theme::TextStyle::Body));
    repeatGapLayout->addWidget(repeatDaysLabel);
    repeatGapLayout->addWidget(repeatDaysSpin_);
    repeatGapLayout->addStretch(1);
    repeatGapHint_ = makeHint(tr("The radio leaves out this many of the tracks last played from this source, or "
                                 "all it played in this many days if that is more, as long as it has others to "
                                 "play. 0 and Off: it may repeat any track. Applies to the next station "
                                 "you start."),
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
    auto* connectionsLabel = new QLabel(tr("Download connections:"), connectionsRow_);
    connectionsLabel->setFont(Theme::font(Theme::TextStyle::Body));
    connectionsLayout->addWidget(connectionsLabel);
    connectionsLayout->addWidget(connectionsSpin_);
    connectionsLayout->addStretch(1);
    connectionsHint_ = makeHint(tr("How many parts of a track are downloaded at once. A service that slows each "
                                   "connection down gives several more in all. Auto: as many as the source "
                                   "suggests. Applies to the next track."),
        widget);

    startTimeoutRow_ = new QWidget(widget);
    startTimeoutSpin_ = new QSpinBox(startTimeoutRow_);
    startTimeoutSpin_->setFont(Theme::font(Theme::TextStyle::Body));
    startTimeoutSpin_->setRange(Config::Settings::kMinStartTimeout, Config::Settings::kMaxStartTimeout);
    //: Seconds, after a number: "20 s"
    startTimeoutSpin_->setSuffix(tr(" s"));
    startTimeoutSpin_->setValue(settings_.sourceStartTimeout(manifest_.id));
    connect(startTimeoutSpin_, &QSpinBox::valueChanged, this, &Page::dirtyChanged);
    auto* startTimeoutLayout = new QHBoxLayout(startTimeoutRow_);
    startTimeoutLayout->setContentsMargins(0, 0, 0, 0);
    startTimeoutLayout->setSpacing(Theme::Spacing::space3);
    auto* startTimeoutLabel = new QLabel(tr("Track start timeout:"), startTimeoutRow_);
    startTimeoutLabel->setFont(Theme::font(Theme::TextStyle::Body));
    startTimeoutLayout->addWidget(startTimeoutLabel);
    startTimeoutLayout->addWidget(startTimeoutSpin_);
    startTimeoutLayout->addStretch(1);
    startTimeoutHint_ = makeHint(tr("How long a track may take to start playing before it is tried again. Raise it "
                                    "when tracks time out on a slow connection. Applies to the next track."),
        widget);

    accountSection_ = new QWidget(widget);
    auto* accountTitle = new QLabel(tr("Account").toUpper(), accountSection_);
    accountTitle->setProperty("hint", true);
    accountTitle->setFont(Theme::font(Theme::TextStyle::LabelUpper));
    statusLabel_ = new QLabel(accountSection_);
    statusLabel_->setFont(Theme::font(Theme::TextStyle::Body));
    statusLabel_->setWordWrap(true);
    signOutButton_ = makeButton(tr("Sign out"), accountSection_);
    cancelButton_ = makeButton(tr("Cancel"), accountSection_);
    connect(signOutButton_, &QPushButton::clicked, this, [this]() { signOutAsync().detach(); });
    connect(cancelButton_, &QPushButton::clicked, this, [this]() { cancelSignInAsync().detach(); });

    auto* statusRow = new QHBoxLayout;
    statusRow->setSpacing(Theme::Spacing::space3);
    statusRow->addWidget(statusLabel_, 1);
    statusRow->addWidget(signOutButton_);
    statusRow->addWidget(cancelButton_);

    authCard_ = new AuthCard(AuthCard::Look::Embedded, accountSection_);
    authCard_->hide();
    connect(authCard_, &AuthCard::submitRequested, this,
        [this](const QJsonObject& fields) { submitAsync(fields).detach(); });
    connect(authCard_, &AuthCard::retryRequested, this, [this]() { signInAsync().detach(); });

    auto* accountLayout = new QVBoxLayout(accountSection_);
    accountLayout->setContentsMargins(0, Theme::Spacing::space3, 0, 0);
    accountLayout->setSpacing(Theme::Spacing::space2);
    accountLayout->addWidget(accountTitle);
    accountLayout->addLayout(statusRow);
    accountLayout->addWidget(authCard_);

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
    layout->addWidget(descriptionLabel_);
    layout->addWidget(enabledCheck_);
    layout->addWidget(offHint_);
    layout->addWidget(connectionRow_);
    layout->addWidget(connectionHint_);
    layout->addWidget(repeatGapRow_);
    layout->addWidget(repeatGapHint_);
    layout->addWidget(connectionsRow_);
    layout->addWidget(connectionsHint_);
    layout->addWidget(startTimeoutRow_);
    layout->addWidget(startTimeoutHint_);
    layout->addWidget(accountSection_);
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
    connect(&authStates_, &Rpc::AuthStates::changed, widget, refreshIfOurs);
    if (browserSignIn_ != nullptr) {
        connect(authCard_, &AuthCard::browserRequested, widget, [this]() { browserSignIn_->start(manifest_.id); });
        connect(browserSignIn_, &SignIn::BrowserSignIn::openChanged, widget, refreshIfOurs);
        connect(browserSignIn_, &SignIn::BrowserSignIn::availableChanged, widget, [this]() { refresh(); });
    }

    refresh();
    return widget;
}

void SourcePage::refresh()
{
    const Rpc::RpcClient* client = sourceManager_.client(manifest_.id);
    const ViewModel::SourceSettings::Facts facts = sourceSettings_.facts(manifest_.id);
    const bool running = facts.running;

    descriptionLabel_->setText(facts.description);
    descriptionLabel_->setVisible(!facts.description.isEmpty());

    QString offText;
    if (!sourceManager_.isEnabled(manifest_.id))
        offText = tr("A switched-off source doesn't start and isn't shown in the sidebar.");
    else if (!running)
        offText = sourceManager_.isUnavailable(manifest_.id) ? tr("The source couldn't be started.") : tr("Starting…");
    offHint_->setText(offText);
    offHint_->setVisible(!offText.isEmpty());

    // Not yet known while the source is starting: shown until it says so.
    usesNetwork_ = facts.usesNetwork;
    connectionRow_->setVisible(usesNetwork_);
    updateConnectionHint();

    repeatGapRow_->setVisible(facts.hasRadio);
    repeatGapHint_->setVisible(facts.hasRadio);

    connectionsRow_->setVisible(facts.downloadsStreams);
    connectionsHint_->setVisible(facts.downloadsStreams);

    startTimeoutRow_->setVisible(facts.downloadsStreams);
    startTimeoutHint_->setVisible(facts.downloadsStreams);

    settingsSection_->setVisible(facts.hasSettings);
    if (facts.hasSettings && settingsClient_ != client) {
        settingsClient_ = client;
        loadSettingsAsync().detach();
    }

    accountSection_->setVisible(facts.needsAuth);
    if (!facts.needsAuth)
        return;

    const Rpc::AuthStates::State state = authStates_.state(manifest_.id);
    if (!state.methods.isEmpty()) {
        authCard_->showPrompt(
            state, browserSignIn_ != nullptr ? browserSignIn_->offer(manifest_.id) : SignIn::BrowserSignIn::Offer());
        authCard_->show();
        showStatus(tr("Signing in…"), cancelButton_);
    } else if (!state.errorMessage.isEmpty()) {
        authCard_->showError(state.errorMessage);
        authCard_->show();
        showStatus(tr("Couldn't sign in"), nullptr);
    } else {
        // Nothing specific known here — ask the source.
        refreshAuthStatusAsync().detach();
    }
}

void SourcePage::showStatus(const QString& text, QPushButton* action)
{
    statusLabel_->setText(text);
    statusLabel_->setVisible(!text.isEmpty());
    signOutButton_->setVisible(action == signOutButton_);
    cancelButton_->setVisible(action == cancelButton_);
}

Rpc::Task<void> SourcePage::refreshAuthStatusAsync()
{
    Rpc::RpcClient* client = sourceManager_.client(manifest_.id);
    if (client == nullptr)
        co_return;
    const QPointer<QWidget> alive = widget_;
    QString status;
    QString detail;
    try {
        const GetStatusResult result = co_await Rpc::authGetStatus(*client);
        status = result.status;
        detail = result.detail.value_or(QString());
    } catch (const std::exception& e) {
        status = QStringLiteral("error");
        detail = QString::fromStdString(e.what());
    }
    // The dialog may be gone (and this page with it — nothing of `this`
    // may be touched then), or a prompt/error may have arrived meanwhile
    // (then refresh() already showed that instead).
    if (!alive)
        co_return;
    const Rpc::AuthStates::State state = authStates_.state(manifest_.id);
    if (!state.methods.isEmpty() || !state.errorMessage.isEmpty())
        co_return;

    if (status == QStringLiteral("authenticated")) {
        authCard_->hide();
        showStatus(tr("Signed in"), signOutButton_);
    } else if (status == QStringLiteral("pending")) {
        authCard_->hide();
        showStatus(tr("Signing in…"), cancelButton_);
    } else if (status == QStringLiteral("error")) {
        authCard_->showError(detail.isEmpty() ? tr("Sign-in failed") : detail);
        authCard_->show();
        showStatus(tr("Couldn't sign in"), nullptr);
    } else {
        authCard_->showSignInNeeded();
        authCard_->show();
        showStatus(QString(), nullptr);
    }
}

Rpc::Task<void> SourcePage::signInAsync()
{
    Rpc::RpcClient* client = sourceManager_.client(manifest_.id);
    if (client == nullptr)
        co_return;
    const QPointer<QWidget> alive = widget_;
    authCard_->setBusy(true);
    try {
        // The prompt, if the flow has one, arrives as auth/prompt —
        // through Rpc::AuthStates, into refresh().
        co_await Rpc::authStart(*client);
    } catch (const std::exception& e) {
        if (alive)
            authCard_->showError(QString::fromStdString(e.what()));
    }
    if (alive)
        authCard_->setBusy(false);
}

Rpc::Task<void> SourcePage::submitAsync(QJsonObject fields)
{
    Rpc::RpcClient* client = sourceManager_.client(manifest_.id);
    if (client == nullptr)
        co_return;
    const QPointer<QWidget> alive = widget_;
    authCard_->setBusy(true);
    try {
        SubmitParams params;
        QMap<QString, QString> form;
        for (auto it = fields.constBegin(); it != fields.constEnd(); ++it)
            form.insert(it.key(), it.value().toString());
        params.form = form;
        // Success arrives as auth/statusChanged, like any other sign-in.
        co_await Rpc::authSubmit(*client, params);
    } catch (const std::exception& e) {
        if (alive)
            authCard_->showError(QString::fromStdString(e.what()));
    }
    if (alive)
        authCard_->setBusy(false);
}

Rpc::Task<void> SourcePage::signOutAsync()
{
    Rpc::RpcClient* client = sourceManager_.client(manifest_.id);
    if (client == nullptr)
        co_return;
    const QPointer<QWidget> alive = widget_;
    // Copied out of `this`: recorded below even if this page is gone by
    // then — the rest of the app must learn the source signed out
    // (auth.logout sends no notification).
    Rpc::AuthStates& authStates = authStates_;
    const QString sourceId = manifest_.id;
    signOutButton_->setEnabled(false);
    QString failure;
    try {
        co_await Rpc::authLogout(*client);
    } catch (const std::exception& e) {
        failure = QString::fromStdString(e.what());
    }
    if (failure.isEmpty())
        authStates.setSignedOut(sourceId);
    if (!alive)
        co_return;
    signOutButton_->setEnabled(true);
    if (!failure.isEmpty())
        showStatus(tr("Couldn't sign out: %1").arg(failure), signOutButton_);
}

Rpc::Task<void> SourcePage::cancelSignInAsync()
{
    Rpc::RpcClient* client = sourceManager_.client(manifest_.id);
    if (client == nullptr)
        co_return;
    // Copied out of `this`, which may be gone once the call returns.
    Rpc::AuthStates& authStates = authStates_;
    const QString sourceId = manifest_.id;
    try {
        co_await Rpc::authCancel(*client);
    } catch (const std::exception&) {
        // Best effort: the flow may have just finished or failed on its own.
    }
    authStates.setSignedOut(sourceId);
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
        text = tr("Its proxy was removed — it uses the system connection.");
    else if (selectedConnection() == QLatin1String(Config::Settings::kSystemConnection))
        text = tr("Uses the system's proxy settings, if any.");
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
