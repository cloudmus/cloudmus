#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QHostAddress>
#include <QLabel>
#include <QNetworkProxy>
#include <QPushButton>
#include <QScopeGuard>
#include <QStyleFactory>
#include <QTcpSocket>
#include <QTest>
#include <QUrl>
#include <QVBoxLayout>

#include <memory>

#include "CopyButton.h"
#include "Core.h"
#include "QrCodeView.h"
#include "RemoteControl.h"
#include "Settings.h"
#include "Settings/RemotePage.h"
#include "Spacing.h"
#include "Style.h"
#include "StyleSheet.h"
#include "TestSupport.h"
#include "Tokens.h"

namespace Tests {

class RemotePageTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        configPath_ = Config::Settings().filePath();
        QFile::remove(configPath_);
        core_ = std::make_unique<App::Core>();
    }

    void cleanup()
    {
        host_.reset();
        page_.reset();
        core_.reset();
        QFile::remove(configPath_);
    }

    void switchTurnsRemoteControlOnAndOff()
    {
        setAddresses({ QStringLiteral("192.168.1.5") });
        openPage();

        QCheckBox* toggle = enabledCheck();
        QVERIFY(toggle != nullptr);
        QVERIFY(!toggle->isChecked());
        QVERIFY(!remote().enabled());
        QVERIFY(!remote().running());
        QVERIFY(!qrCode()->isVisible());

        toggle->setChecked(true);
        QVERIFY(remote().enabled());
        QVERIFY(remote().running());
        QVERIFY(!page_->isDirty());
        QVERIFY(qrCode()->isVisible());
        QCOMPARE(qrCode()->content(), remote().shownLink());

        // Copy button puts shownLink on the clipboard.
        auto* copy = host_->findChild<Ui::CopyButton*>();
        QVERIFY(copy != nullptr && copy->isVisible());
        QTest::mouseClick(copy, Qt::LeftButton);
        QCOMPARE(QGuiApplication::clipboard()->text(), remote().shownLink());

        toggle->setChecked(false);
        QVERIFY(!remote().enabled());
        QVERIFY(!remote().running());
        QVERIFY(!qrCode()->isVisible());
    }

    void anotherNetworkMovesToNextAndIsHiddenWithOneLink()
    {
        QStringList hosts { QStringLiteral("192.168.1.5"), QStringLiteral("10.0.0.2") };
        setAddresses(hosts);
        openPage();
        enabledCheck()->setChecked(true);

        QPushButton* nextButton = buttonTexted(QStringLiteral("Another network"));
        QVERIFY(nextButton != nullptr);
        QVERIFY(nextButton->isVisible());

        const QString first = remote().shownLink();
        QCOMPARE(qrCode()->content(), first);
        QVERIFY(showsText(
            QStringLiteral("Address in the code: %1 (network 1 of 2). If the phone can't open it, try another network.")
                .arg(QUrl(first).authority())));

        nextButton->click();
        const QString second = remote().shownLink();
        QVERIFY(second != first);
        QCOMPARE(qrCode()->content(), second);
        QVERIFY(showsText(
            QStringLiteral("Address in the code: %1 (network 2 of 2). If the phone can't open it, try another network.")
                .arg(QUrl(second).authority())));

        // Screenshots of the running page in light and dark themes when asked.
        saveThemeShots();

        // With only one link, "Another network" hides and the address drops the counter.
        setAddresses({ QStringLiteral("10.0.0.2") });
        QVERIFY(!nextButton->isVisible());
        QVERIFY(showsText(QStringLiteral("Address in the code: %1").arg(QUrl(remote().shownLink()).authority())));
    }

    void showsNoNetworkTextWhenRunningWithoutLinks()
    {
        setAddresses({ });
        openPage();
        enabledCheck()->setChecked(true);

        QVERIFY(remote().running());
        QVERIFY(remote().links().isEmpty());
        QVERIFY(!qrCode()->isVisible());
        QVERIFY(showsText(QStringLiteral(
            "This device isn't connected to a network. Connect it to Wi-Fi or a cable, or turn on its hotspot.")));
        QVERIFY(showsText(QStringLiteral(
            "If the page doesn't open on the phone, allow incoming connections to port %1 in this computer's firewall.")
                .arg(remote().port())));
    }

    void newCodeChangesTheLink()
    {
        setAddresses({ QStringLiteral("192.168.1.5") });
        openPage();
        enabledCheck()->setChecked(true);

        const QString before = remote().shownLink();
        QCOMPARE(qrCode()->content(), before);
        QPushButton* newCodeButton = buttonTexted(QStringLiteral("New code"));
        QVERIFY(newCodeButton != nullptr && newCodeButton->isVisible());

        newCodeButton->click();
        const QString after = remote().shownLink();
        QVERIFY(!after.isEmpty());
        QVERIFY(after != before);
        QCOMPARE(qrCode()->content(), after);
        QVERIFY(await(page_->apply()));
    }

    void showsBlockedDevicesAndUnblocksThem()
    {
        setAddresses({ QStringLiteral("192.168.1.5") });
        openPage();
        enabledCheck()->setChecked(true);

        auto* blockedSection = host_->findChild<QWidget*>(QStringLiteral("remoteBlockedSection"));
        QVERIFY(blockedSection != nullptr);
        QVERIFY(!blockedSection->isVisible());

        QTcpSocket socket;
        socket.setProxy(QNetworkProxy::NoProxy);
        const QByteArray key = core_->settings().webRemoteKey().toLatin1();
        const QByteArray fox = QUrl::toPercentEncoding(QStringLiteral("🦊"));
        connect(&socket, &QTcpSocket::connected, this, [&socket, key, fox]() {
            socket.write("GET /api/events?animal=" + fox + "&manual=1 HTTP/1.1\r\n"
                "Host: localhost\r\n"
                "Authorization: Bearer " + key + "\r\n"
                "X-CloudMus-Client: blockedClient_01\r\n\r\n");
        });
        socket.connectToHost(QHostAddress::LocalHost, quint16(remote().port()));
        QTRY_COMPARE(remote().clients(), 1);

        remote().blockGuest(QStringLiteral("blockedClient_01"));
        QTRY_COMPARE(remote().blockedGuests().size(), 1);
        QVERIFY(blockedSection->isVisible());
        QVERIFY(showsText(QStringLiteral("🦊")));

        QPushButton* unblockButton = buttonTexted(QStringLiteral("Unblock"));
        QVERIFY(unblockButton != nullptr && unblockButton->isVisible());
        unblockButton->click();
        QVERIFY(remote().blockedGuests().isEmpty());
        QVERIFY(!blockedSection->isVisible());
    }

private:
    ViewModel::RemoteControl& remote() { return core_->remoteControl(); }

    void setAddresses(QStringList hosts)
    {
        remote().setAddressProvider([hosts = std::move(hosts)]() { return hosts; });
    }

    void openPage()
    {
        page_ = std::make_unique<Ui::Settings::RemotePage>(remote());
        host_ = std::make_unique<QDialog>();
        host_->setProperty("themed", true);
        auto* layout = new QVBoxLayout(host_.get());
        layout->setContentsMargins(
            Theme::Spacing::space5, Theme::Spacing::space5, Theme::Spacing::space5, Theme::Spacing::space5);
        layout->addWidget(page_->createWidget(host_.get()));
        layout->addStretch(1);
        host_->resize(680, 560);
        host_->show();
        QVERIFY(QTest::qWaitForWindowExposed(host_.get()));
    }

    QCheckBox* enabledCheck() const { return host_->findChild<QCheckBox*>(); }
    Ui::QrCodeView* qrCode() const { return host_->findChild<Ui::QrCodeView*>(); }

    QPushButton* buttonTexted(const QString& text) const
    {
        for (QPushButton* button : host_->findChildren<QPushButton*>()) {
            if (button->text() == text)
                return button;
        }
        return nullptr;
    }

    bool showsText(const QString& text) const
    {
        for (const QLabel* label : host_->findChildren<QLabel*>()) {
            if (label->isVisible() && label->text() == text)
                return true;
        }
        return false;
    }

    // For looking at it: CLOUDMUS_REMOTE_SHOTS=<directory>.
    void saveThemeShots() const
    {
        const QString dir = qEnvironmentVariable("CLOUDMUS_REMOTE_SHOTS");
        if (dir.isEmpty())
            return;
        QDir().mkpath(dir);
        const QString prevSheet = qApp->styleSheet();
        const auto restore = qScopeGuard([&]() {
            Theme::setModeOverride(std::nullopt);
            qApp->setStyleSheet(prevSheet);
        });
        QApplication::setStyle(new Theme::CloudMusStyle(QStyleFactory::create(QStringLiteral("Fusion"))));
        for (const Theme::Mode mode : { Theme::Mode::Light, Theme::Mode::Dark }) {
            Theme::setModeOverride(mode);
            qApp->setStyleSheet(Theme::buildStyleSheet(mode));
            host_->adjustSize();
            if (host_->width() < 680)
                host_->resize(680, host_->height());
            QTest::qWait(50);
            const QString tag = mode == Theme::Mode::Dark ? QStringLiteral("dark") : QStringLiteral("light");
            host_->grab().save(dir + QStringLiteral("/remote-page-") + tag + QStringLiteral(".png"));
        }
    }

    QString configPath_;
    std::unique_ptr<App::Core> core_;
    std::unique_ptr<Ui::Settings::RemotePage> page_;
    std::unique_ptr<QDialog> host_;
};

QObject* makeRemotePageTest() { return new RemotePageTest; }

} // namespace Tests

#include "RemotePageTest.moc"
