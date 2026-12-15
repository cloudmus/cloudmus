#include "Settings/RemotePage.h"

#include <QCheckBox>
#include <QEvent>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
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

QString RemotePage::title() const { return tr("Web remote"); }

int RemotePage::estimatedHeight() const { return remote_.enabled() ? 420 : 120; }

QWidget* RemotePage::createWidget(QWidget* parent)
{
    auto* widget = new QWidget(parent);
    widget_ = widget;
    widget->installEventFilter(this);

    refreshTimer_ = new QTimer(widget);
    refreshTimer_->setInterval(kAddressRefreshMs);
    connect(refreshTimer_, &QTimer::timeout, &remote_, &ViewModel::RemoteControl::refreshAddresses);

    enabledCheck_ = new QCheckBox(tr("Let devices on this network control the music"), widget);
    enabledCheck_->setFont(Theme::font(Theme::TextStyle::Body));
    enabledCheck_->setChecked(remote_.enabled());
    connect(enabledCheck_, &QCheckBox::toggled, this, [this](bool on) { remote_.setEnabled(on); });

    auto* description = makeHint(widget,
        tr("Anyone who scans the code or gets the link can play, skip and change the queue. "
           "Your playlists and likes aren't shown."));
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

    auto* layout = new QVBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(Theme::Spacing::space2);
    layout->addWidget(enabledCheck_);
    layout->addWidget(description);
    layout->addWidget(errorLabel_);
    layout->addWidget(runningSection_);

    const auto onChange = [this]() { refresh(); };
    connect(&remote_, &ViewModel::RemoteControl::enabledChanged, widget, onChange);
    connect(&remote_, &ViewModel::RemoteControl::runningChanged, widget, onChange);
    connect(&remote_, &ViewModel::RemoteControl::linksChanged, widget, onChange);
    connect(&remote_, &ViewModel::RemoteControl::shownLinkChanged, widget, onChange);
    connect(&remote_, &ViewModel::RemoteControl::shownIndexChanged, widget, onChange);
    connect(&remote_, &ViewModel::RemoteControl::portChanged, widget, onChange);
    connect(&remote_, &ViewModel::RemoteControl::clientsChanged, widget, onChange);
    connect(&remote_, &ViewModel::RemoteControl::errorChanged, widget, onChange);

    refresh();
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

} // namespace Ui::Settings
