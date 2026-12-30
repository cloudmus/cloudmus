#include "Settings/RemotePage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include "CopyButton.h"
#include "QrCodeView.h"
#include "RemoteControl.h"
#include "Settings/PageWidgets.h"
#include "Spacing.h"
#include "Typography.h"

namespace Ui::Settings {

namespace {

constexpr int kAddressRefreshMs = 5000;

QPushButton* makeSecondaryButton(const QString& text, QWidget* parent)
{
    auto* button = new QPushButton(text, parent);
    button->setProperty("variant", "secondary");
    button->setFont(Theme::font(Theme::TextStyle::Button));
    return button;
}

} // namespace

RemotePage::RemotePage(ViewModel::RemoteControl& remote, QObject* parent)
    : Page(parent)
    , remote_(remote)
{
}

QString RemotePage::title() const { return tr("Remote and speakers"); }

int RemotePage::estimatedHeight() const { return remote_.enabled() ? 420 : 120; }

QWidget* RemotePage::createWidget(QWidget* parent)
{
    auto* widget = new QWidget(parent);
    widget_ = widget;
    widget->installEventFilter(this);

    refreshTimer_ = new QTimer(widget);
    refreshTimer_->setInterval(kAddressRefreshMs);
    connect(refreshTimer_, &QTimer::timeout, &remote_, &ViewModel::RemoteControl::refreshAddresses);

    enabledCheck_ = new QCheckBox(tr("Let devices on this network connect"), widget);
    enabledCheck_->setFont(Theme::font(Theme::TextStyle::Body));
    enabledCheck_->setChecked(remote_.enabled());
    connect(enabledCheck_, &QCheckBox::toggled, this, [this](bool on) { remote_.setEnabled(on); });

    auto* description = makeHint(widget,
        tr("A phone or a computer that scans the code or opens the link becomes a remote: it can play, skip and "
           "change the queue. If you allow it below, it's a speaker too. Your playlists and likes aren't shown."));
    description->setWordWrap(true);

    errorLabel_ = new QLabel(widget);
    errorLabel_->setProperty("error", true);
    errorLabel_->setFont(Theme::font(Theme::TextStyle::BodySecondary));
    errorLabel_->setWordWrap(true);
    errorLabel_->setTextFormat(Qt::PlainText);
    errorLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    // --- shown while the remote is running
    runningSection_ = new QWidget(widget);
    auto* runningLayout = new QVBoxLayout(runningSection_);
    runningLayout->setContentsMargins(0, Theme::Spacing::space2, 0, 0);
    runningLayout->setSpacing(Theme::Spacing::space3);

    codeSection_ = new QWidget(runningSection_);
    auto* codeLayout = new QVBoxLayout(codeSection_);
    codeLayout->setContentsMargins(0, 0, 0, 0);
    codeLayout->setSpacing(Theme::Spacing::space2);

    qrCode_ = new QrCodeView(codeSection_);
    codeLayout->addWidget(qrCode_, 0, Qt::AlignLeft);

    linkLabel_ = new QLabel(codeSection_);
    linkLabel_->setFont(QFont(QStringLiteral("monospace")));
    linkLabel_->setTextFormat(Qt::PlainText);
    linkLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    copyButton_ = new CopyButton(codeSection_);
    copyButton_->setSource([this]() { return remote_.shownLink(); });
    copyButton_->setToolTip(tr("Copy link"));
    copyButton_->setAccessibleName(copyButton_->toolTip());

    auto* linkRow = new QHBoxLayout;
    linkRow->setContentsMargins(0, 0, 0, 0);
    linkRow->setSpacing(Theme::Spacing::space2);
    linkRow->addWidget(linkLabel_);
    linkRow->addWidget(copyButton_);
    linkRow->addStretch(1);
    codeLayout->addLayout(linkRow);

    addressLabel_ = makeHint(codeSection_);
    addressLabel_->setWordWrap(true);
    addressLabel_->setTextFormat(Qt::PlainText);
    codeLayout->addWidget(addressLabel_);

    nextNetworkButton_ = makeSecondaryButton(tr("Another network"), codeSection_);
    connect(nextNetworkButton_, &QPushButton::clicked, &remote_, &ViewModel::RemoteControl::showNextLink);
    codeLayout->addWidget(nextNetworkButton_, 0, Qt::AlignLeft);

    noNetworkLabel_ = makeHint(runningSection_,
        tr("This device isn't connected to a network. Connect it to Wi-Fi or a cable, or turn on its hotspot."));
    noNetworkLabel_->setWordWrap(true);

    clientsLabel_ = new QLabel(runningSection_);
    clientsLabel_->setFont(Theme::font(Theme::TextStyle::Body));
    clientsLabel_->setTextFormat(Qt::PlainText);

    auto* newCodeButton = makeSecondaryButton(tr("New code"), runningSection_);
    connect(newCodeButton, &QPushButton::clicked, &remote_, &ViewModel::RemoteControl::newCode);
    auto* newCodeHint = makeHint(runningSection_, tr("Links given out before stop working."));
    newCodeHint->setWordWrap(true);

    auto* newCodeRow = new QHBoxLayout;
    newCodeRow->setContentsMargins(0, 0, 0, 0);
    newCodeRow->setSpacing(Theme::Spacing::space3);
    newCodeRow->addWidget(newCodeButton);
    newCodeRow->addWidget(newCodeHint, 1);

    firewallHint_ = makeHint(runningSection_);
    firewallHint_->setWordWrap(true);
    firewallHint_->setTextFormat(Qt::PlainText);

    runningLayout->addWidget(codeSection_);
    runningLayout->addWidget(noNetworkLabel_);
    runningLayout->addWidget(clientsLabel_);
    runningLayout->addLayout(newCodeRow);
    runningLayout->addWidget(firewallHint_);

    // --- guests' devices as speakers (shown while the remote is enabled)
    speakersSection_ = new QWidget(widget);
    auto* speakersLayout = new QVBoxLayout(speakersSection_);
    speakersLayout->setContentsMargins(0, Theme::Spacing::space3, 0, 0);
    speakersLayout->setSpacing(Theme::Spacing::space1);
    speakersCheck_ = new QCheckBox(tr("Let guests play the sound on their devices"), speakersSection_);
    speakersCheck_->setObjectName(QStringLiteral("remoteSpeakers"));
    speakersCheck_->setFont(Theme::font(Theme::TextStyle::Body));
    speakersCheck_->setChecked(remote_.speakersAllowed());
    connect(speakersCheck_, &QCheckBox::toggled, this, [this](bool on) { remote_.setSpeakersAllowed(on); });
    auto* speakersHint = makeHint(speakersSection_,
        tr("Phones and computers with the remote open can play the music together with this device, "
           "each as a speaker in the room. They are set up from the speaker button in the player."));
    speakersHint->setWordWrap(true);
    speakersLayout->addWidget(speakersCheck_);
    speakersLayout->addWidget(speakersHint);
    formatBox_ = new QWidget(speakersSection_);
    auto* formatLayout = new QVBoxLayout(formatBox_);
    formatLayout->setContentsMargins(0, Theme::Spacing::space2, 0, 0);
    formatLayout->setSpacing(Theme::Spacing::space1);
    auto* formatRow = new QHBoxLayout;
    formatRow->setSpacing(Theme::Spacing::space3);
    auto* formatLabel = new QLabel(tr("Sound for the speakers"), formatBox_);
    formatLabel->setFont(Theme::font(Theme::TextStyle::Body));
    formatCombo_ = new QComboBox(formatBox_);
    formatCombo_->setObjectName(QStringLiteral("remoteSpeakerFormat"));
    formatCombo_->setFont(Theme::font(Theme::TextStyle::Body));
    const QVariantList formats = remote_.speakerFormats();
    for (const QVariant& item : formats) {
        const QVariantMap format = item.toMap();
        formatCombo_->addItem(format.value(QStringLiteral("name")).toString(), format.value(QStringLiteral("id")));
    }
    connect(formatCombo_, &QComboBox::activated, this,
        [this](int index) { remote_.setSpeakerFormat(formatCombo_->itemData(index).toString()); });
    formatRow->addWidget(formatLabel);
    formatRow->addWidget(formatCombo_);
    formatRow->addStretch(1);
    auto* formatHint = makeHint(
        formatBox_, tr("Opus sounds the same to most ears and takes a third of the network FLAC does."));
    formatHint->setWordWrap(true);
    formatLayout->addLayout(formatRow);
    formatLayout->addWidget(formatHint);
    speakersLayout->addWidget(formatBox_);

    // --- activity notification duration (shown while the remote is enabled)
    activitySection_ = new QWidget(widget);
    auto* activityLayout = new QVBoxLayout(activitySection_);
    activityLayout->setContentsMargins(0, Theme::Spacing::space3, 0, 0);
    activityLayout->setSpacing(Theme::Spacing::space1);
    auto* activityRow = new QHBoxLayout;
    activityRow->setContentsMargins(0, 0, 0, 0);
    activityRow->setSpacing(Theme::Spacing::space3);
    auto* activityLabel = new QLabel(tr("Activity notifications"), activitySection_);
    activityLabel->setFont(Theme::font(Theme::TextStyle::Body));
    activitySecondsSpin_ = new QSpinBox(activitySection_);
    activitySecondsSpin_->setObjectName(QStringLiteral("remoteActivitySeconds"));
    activitySecondsSpin_->setFont(Theme::font(Theme::TextStyle::Body));
    activitySecondsSpin_->setRange(remote_.activityDisplayMinSeconds(), remote_.activityDisplayMaxSeconds());
    //: Seconds, after a number: "2 s"
    activitySecondsSpin_->setSuffix(QLatin1Char(' ') + tr("s"));
    activitySecondsSpin_->setValue(remote_.activityDisplaySeconds());
    connect(activitySecondsSpin_, &QSpinBox::valueChanged, this,
        [this](int seconds) { remote_.setActivityDisplaySeconds(seconds); });
    activityRow->addWidget(activityLabel);
    activityRow->addWidget(activitySecondsSpin_);
    activityRow->addStretch(1);
    auto* activityHint = makeHint(activitySection_, tr("How long a guest's action stays on screen."));
    activityHint->setWordWrap(true);
    activityLayout->addLayout(activityRow);
    activityLayout->addWidget(activityHint);

    // --- blocked devices (shown even while the remote is off)
    blockedSection_ = new QWidget(widget);
    blockedSection_->setObjectName(QStringLiteral("remoteBlockedSection"));
    auto* blockedLayout = new QVBoxLayout(blockedSection_);
    blockedLayout->setContentsMargins(0, Theme::Spacing::space3, 0, 0);
    blockedLayout->setSpacing(Theme::Spacing::space2);
    auto* blockedTitle = new QLabel(tr("Blocked devices"), blockedSection_);
    blockedTitle->setFont(Theme::font(Theme::TextStyle::Title));
    blockedLayout->addWidget(blockedTitle);
    blockedRows_ = new QVBoxLayout;
    blockedRows_->setContentsMargins(0, 0, 0, 0);
    blockedRows_->setSpacing(Theme::Spacing::space2);
    blockedLayout->addLayout(blockedRows_);

    auto* layout = new QVBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(Theme::Spacing::space2);
    layout->addWidget(enabledCheck_);
    layout->addWidget(description);
    layout->addWidget(errorLabel_);
    layout->addWidget(runningSection_);
    layout->addWidget(speakersSection_);
    layout->addWidget(activitySection_);
    layout->addWidget(blockedSection_);

    const auto onChange = [this]() { refresh(); };
    connect(&remote_, &ViewModel::RemoteControl::enabledChanged, widget, onChange);
    connect(&remote_, &ViewModel::RemoteControl::speakersAllowedChanged, widget, onChange);
    connect(&remote_, &ViewModel::RemoteControl::speakerFormatChanged, widget, onChange);
    connect(&remote_, &ViewModel::RemoteControl::runningChanged, widget, onChange);
    connect(&remote_, &ViewModel::RemoteControl::linksChanged, widget, onChange);
    connect(&remote_, &ViewModel::RemoteControl::shownLinkChanged, widget, onChange);
    connect(&remote_, &ViewModel::RemoteControl::shownIndexChanged, widget, onChange);
    connect(&remote_, &ViewModel::RemoteControl::portChanged, widget, onChange);
    connect(&remote_, &ViewModel::RemoteControl::clientsChanged, widget, onChange);
    connect(&remote_, &ViewModel::RemoteControl::activityDisplaySecondsChanged, widget, onChange);
    connect(&remote_, &ViewModel::RemoteControl::blockedGuestsChanged, widget, [this]() { refreshBlocked(); });
    connect(&remote_, &ViewModel::RemoteControl::errorChanged, widget, onChange);

    refresh();
    refreshBlocked();
    return widget;
}

Rpc::Task<bool> RemotePage::apply() { co_return true; }

bool RemotePage::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == widget_ && refreshTimer_) {
        if (event->type() == QEvent::Show) {
            remote_.refreshAddresses();
            refreshTimer_->start();
        } else if (event->type() == QEvent::Hide) {
            refreshTimer_->stop();
        }
    }
    return Page::eventFilter(watched, event);
}

void RemotePage::refresh()
{
    if (!widget_)
        return;

    if (enabledCheck_->isChecked() != remote_.enabled()) {
        const QSignalBlocker block(enabledCheck_);
        enabledCheck_->setChecked(remote_.enabled());
    }
    if (speakersSection_)
        speakersSection_->setVisible(remote_.enabled());
    if (formatBox_) {
        formatBox_->setVisible(remote_.speakersAllowed());
        formatCombo_->setCurrentIndex(qMax(0, formatCombo_->findData(remote_.speakerFormat())));
    }
    if (speakersCheck_ && speakersCheck_->isChecked() != remote_.speakersAllowed()) {
        const QSignalBlocker block(speakersCheck_);
        speakersCheck_->setChecked(remote_.speakersAllowed());
    }
    if (activitySection_)
        activitySection_->setVisible(remote_.enabled());
    if (activitySecondsSpin_ && activitySecondsSpin_->value() != remote_.activityDisplaySeconds()) {
        const QSignalBlocker block(activitySecondsSpin_);
        activitySecondsSpin_->setValue(remote_.activityDisplaySeconds());
    }

    const QString error = remote_.error();
    errorLabel_->setText(error);
    errorLabel_->setVisible(!error.isEmpty());

    const bool running = remote_.running();
    runningSection_->setVisible(running);
    if (!running) {
        qrCode_->setContent({ });
        return;
    }

    const QStringList& links = remote_.links();
    const QString link = remote_.shownLink();
    const bool hasLink = !link.isEmpty();
    codeSection_->setVisible(hasLink);
    noNetworkLabel_->setVisible(!hasLink);
    if (hasLink) {
        qrCode_->setContent(link);
        linkLabel_->setText(link);
        const QString address = QUrl(link).authority();
        if (links.size() > 1) {
            addressLabel_->setText(
                tr("Address in the code: %1 (network %2 of %3). If the phone can't open it, try another network.")
                    .arg(address)
                    .arg(remote_.shownIndex() + 1)
                    .arg(links.size()));
        } else {
            addressLabel_->setText(tr("Address in the code: %1").arg(address));
        }
        nextNetworkButton_->setVisible(links.size() > 1);
    } else {
        qrCode_->setContent({ });
    }

    const int clients = remote_.clients();
    clientsLabel_->setVisible(clients > 0);
    if (clients > 0)
        clientsLabel_->setText(tr("Open now: %1").arg(clients));

    const int port = remote_.port();
    firewallHint_->setVisible(port > 0);
    if (port > 0) {
        firewallHint_->setText(tr(
            "If the page doesn't open on the phone, allow incoming connections to port %1 in this computer's firewall.")
                .arg(port));
    }
}

void RemotePage::refreshBlocked()
{
    if (!blockedSection_ || !blockedRows_)
        return;
    while (QLayoutItem* item = blockedRows_->takeAt(0)) {
        if (QWidget* w = item->widget())
            w->deleteLater();
        delete item;
    }
    const QVariantList blocked = remote_.blockedGuests();
    for (const QVariant& item : blocked) {
        const QVariantMap map = item.toMap();
        const QString id = map.value(QStringLiteral("id")).toString();
        const QString emoji = map.value(QStringLiteral("emoji")).toString();
        const QString address = map.value(QStringLiteral("address")).toString();

        auto* row = new QWidget(blockedSection_);
        auto* rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(Theme::Spacing::space2);

        auto* emojiLabel = new QLabel(emoji, row);
        QFont emojiF = Theme::font(Theme::TextStyle::Body);
        emojiF.setPixelSize(18);
        emojiLabel->setFont(emojiF);
        emojiLabel->setTextFormat(Qt::PlainText);
        rowLayout->addWidget(emojiLabel);

        if (!address.isEmpty()) {
            auto* addrLabel = makeHint(row, address);
            addrLabel->setFont(QFont(QStringLiteral("monospace")));
            addrLabel->setTextFormat(Qt::PlainText);
            rowLayout->addWidget(addrLabel);
        }
        rowLayout->addStretch(1);

        auto* unblockButton = makeSecondaryButton(tr("Unblock"), row);
        connect(unblockButton, &QPushButton::clicked, this, [this, id]() { remote_.unblockGuest(id); });
        rowLayout->addWidget(unblockButton);

        blockedRows_->addWidget(row);
        if (blockedSection_->isVisible())
            row->show();
    }
    blockedSection_->setVisible(!blocked.isEmpty());
}

} // namespace Ui::Settings
