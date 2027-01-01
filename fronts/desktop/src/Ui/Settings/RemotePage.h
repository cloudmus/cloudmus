#pragma once

#include <QPointer>

#include "Settings/Page.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTimer;
class QVBoxLayout;

namespace ViewModel {
class RemoteControl;
}

namespace Ui {
class CopyButton;
class QrCodeView;
}

namespace Ui::Settings {

// Settings page for the local-network web remote (docs/web-remote.md).
// Every action takes effect immediately on ViewModel::RemoteControl.
class RemotePage : public Page {
    Q_OBJECT

public:
    explicit RemotePage(ViewModel::RemoteControl& remote, QObject* parent = nullptr);

    QString id() const override { return QStringLiteral("remote"); }
    QString title() const override;
    QString iconName() const override { return QStringLiteral("smartphone"); }
    int estimatedHeight() const override;

    QWidget* createWidget(QWidget* parent) override;
    bool isDirty() const override { return false; }
    Rpc::Task<bool> apply() override;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void refresh();
    void refreshBlocked();

    ViewModel::RemoteControl& remote_;
    QPointer<QWidget> widget_;
    QPointer<QTimer> refreshTimer_;
    QPointer<QCheckBox> enabledCheck_;
    QPointer<QCheckBox> speakersCheck_;
    QPointer<QWidget> formatBox_; // while they are allowed
    QPointer<QComboBox> formatCombo_;
    QPointer<QWidget> speakersSection_;
    QPointer<QLabel> errorLabel_;
    QPointer<QWidget> runningSection_;
    QPointer<QWidget> codeSection_;
    QPointer<QrCodeView> qrCode_;
    QPointer<QLabel> linkLabel_;
    QPointer<CopyButton> copyButton_;
    QPointer<QLabel> addressLabel_;
    QPointer<QPushButton> nextNetworkButton_;
    QPointer<QLabel> noNetworkLabel_;
    QPointer<QLabel> clientsLabel_;
    QPointer<QLabel> firewallHint_;
    QPointer<QWidget> activitySection_;
    QPointer<QSpinBox> activitySecondsSpin_;
    QPointer<QWidget> blockedSection_;
    QPointer<QVBoxLayout> blockedRows_;
};

} // namespace Ui::Settings
