#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QHostAddress>
#include <QLabel>
#include <QNetworkProxy>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QStyleFactory>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <random>

#include "CalibrationSignal.h"
#include "CopyButton.h"
#include "Core.h"
#include "FakeUpstream.h"
#include "MicrophoneCapture.h"
#include "NowPlayingBar.h"
#include "QrCodeView.h"
#include "RemoteControl.h"
#include "Settings.h"
#include "Settings/RemotePage.h"
#include "Spacing.h"
#include "SpeakerRoom.h"
#include "SpeakersPanel.h"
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

    void speakersArePlacedInTheRoom()
    {
        setAddresses({ QStringLiteral("192.168.1.5") });
        openPage();
        enabledCheck()->setChecked(true);
        auto* allow = host_->findChild<QCheckBox*>(QStringLiteral("remoteSpeakers"));
        QVERIFY(allow != nullptr && host_->findChild<Ui::SpeakerRoom*>() == nullptr);
        allow->setChecked(true);
        QVERIFY(remote().speakersAllowed());
        QWidget box;
        auto* layout = new QVBoxLayout(&box);
        auto* room = new Ui::SpeakerRoom(remote(), &box);
        layout->addWidget(room);
        box.show();
        const auto place = [&](const char* name) {
            return room->findChild<QAbstractButton*>(QStringLiteral("speakerPlace-") + QLatin1String(name));
        };
        // Of the rows there now, this device's first.
        const auto rows = [&]<typename Widget>(Widget*, const char* name) {
            QList<Widget*> shown;
            const auto all = room->findChildren<Widget*>(QLatin1String(name));
            for (Widget* widget : all) {
                if (!widget->isHidden())
                    shown.append(widget);
            }
            return shown;
        };
        const auto chips = [&]() { return rows(static_cast<QPushButton*>(nullptr), "speakerChip"); };
        const auto volumes = [&]() { return rows(static_cast<QSlider*>(nullptr), "speakerVolume"); };
        const auto offsets = [&]() { return rows(static_cast<QSpinBox*>(nullptr), "speakerOffset"); };
        QVERIFY(place("stereo")->isChecked());
        QVERIFY(!volumes().first()->isVisible());

        // This device's own place needs no guests.
        QTest::mouseClick(place("frontLeft"), Qt::LeftButton, { }, QPoint(8, 8));
        QTRY_VERIFY(place("frontLeft")->isChecked());
        QVERIFY(!place("stereo")->isChecked());

        QTcpSocket events;
        send(events, "GET /api/events?animal=" + QUrl::toPercentEncoding(QStringLiteral("🦊")) + "&manual=1", { });
        QTRY_COMPARE(remote().clients(), 1);
        QTcpSocket join;
        send(join, "POST /api/speaker", R"({"on":true,"place":"rear"})");
        QTRY_COMPARE(chips().size(), 2);
        QCOMPARE(chips().last()->text(), QStringLiteral("🦊"));

        // Both are adjusted side by side, whichever is chosen.
        QVERIFY(volumes().first()->isVisible());
        volumes().last()->setValue(60);
        QTRY_COMPARE(guest().value(QStringLiteral("volume")).toInt(), 60);
        volumes().first()->setValue(35);
        QTRY_COMPARE(remote().speakers().first().toMap().value(QStringLiteral("volume")).toInt(), 35);
        QCOMPARE(guest().value(QStringLiteral("volume")).toInt(), 60);
        offsets().last()->setValue(-120);
        QTRY_COMPARE(guest().value(QStringLiteral("offsetMs")).toDouble(), -120.0);
        QCOMPARE(offsets().first()->value(), 0);
        // Back to zero at a press; a zero has nothing to reset.
        const auto resets = rows(static_cast<QPushButton*>(nullptr), "speakerOffsetReset");
        QCOMPARE(resets.size(), 2);
        QVERIFY(!resets.first()->isEnabled() && resets.last()->isEnabled());
        resets.last()->click();
        QCOMPARE(guest().value(QStringLiteral("offsetMs")).toDouble(), 0.0);
        QVERIFY(!resets.last()->isEnabled());

        // The guest chosen, then the place.
        chips().last()->click();
        QTRY_VERIFY(place("rear")->isChecked());
        place("rearLeft")->click();
        QTRY_COMPARE(guest().value(QStringLiteral("place")).toString(), QStringLiteral("rearLeft"));

        // And dragged there: this device, from its place to another one.
        QAbstractButton* from = place("frontLeft");
        const QPoint grip(from->width() / 2, 43);
        const QPoint over = from->mapFrom(room, place("center")->geometry().center());
        QTest::mousePress(from, Qt::LeftButton, { }, grip);
        QTest::mouseMove(from, (grip + over) / 2);
        QTest::mouseMove(from, over);
        saveThemeShots(QStringLiteral("speakers-drag"));
        QTest::mouseRelease(from, Qt::LeftButton, { }, over);
        QTRY_COMPARE(remote().speakers().first().toMap().value(QStringLiteral("place")).toString(),
            QStringLiteral("center"));
        QCOMPARE(guest().value(QStringLiteral("place")).toString(), QStringLiteral("rearLeft"));
        saveThemeShots(QStringLiteral("speakers"));

        // Gone: back to this device alone.
        QTcpSocket leave;
        send(leave, "POST /api/speaker", R"({"on":false})");
        QTRY_COMPARE(remote().speakers().size(), 1);
        QTRY_COMPARE(chips().size(), 1);
        QVERIFY(place("center")->isChecked());
        QVERIFY(!volumes().first()->isVisible());
    }

    void speakersPanelFollowsTheSpeakers()
    {
        setAddresses({ QStringLiteral("192.168.1.5") });
        remote().setEnabled(true);
        remote().setSpeakersAllowed(true);
        QPointer<Ui::SpeakersPanel> panel = new Ui::SpeakersPanel(remote());
        QWidget button;
        button.show();
        panel->popup(&button);
        const int aloneHeight = panel->height();

        QTcpSocket events;
        send(events, "GET /api/events?animal=" + QUrl::toPercentEncoding(QStringLiteral("🦊")) + "&manual=1", { });
        QTRY_COMPARE(remote().clients(), 1);
        QTcpSocket join;
        send(join, "POST /api/speaker", R"({"on":true})");
        QTRY_VERIFY(panel->height() > aloneHeight);
        shoot(*panel, QStringLiteral("speakers-panel"));
        // Not allowed any more: there's nothing to adjust.
        remote().setSpeakersAllowed(false);
        QTRY_VERIFY(panel.isNull());
    }

    void speakersPanelShowsHowBusyTheNetworkIs()
    {
        setAddresses({ QStringLiteral("192.168.1.5") });
        remote().setEnabled(true);
        remote().setSpeakersAllowed(true);
        QWidget button;
        button.show();
        auto* panel = new Ui::SpeakersPanel(remote());
        panel->popup(&button);
        auto* meter = panel->findChild<QProgressBar*>(QStringLiteral("speakerNetworkMeter"));
        auto* total = panel->findChild<QLabel*>(QStringLiteral("speakerNetworkText"));
        auto* each = panel->findChild<QLabel*>(QStringLiteral("speakerLoads"));
        QVERIFY(meter && total && each);
        QVERIFY(!meter->isVisible());

        QTcpSocket fox, panda, foxJoins, pandaJoins;
        const QByteArray events = "GET /api/events?manual=1&animal=";
        send(fox, events + QUrl::toPercentEncoding(QStringLiteral("🦊")), { });
        send(panda, events + QUrl::toPercentEncoding(QStringLiteral("🐼")), { }, "speakerClient_02");
        QTRY_COMPARE(remote().clients(), 2);
        send(foxJoins, "POST /api/speaker", R"({"on":true})");
        send(pandaJoins, "POST /api/speaker", R"({"on":true})", "speakerClient_02");
        QTRY_COMPARE(remote().speakers().size(), 3);
        QVERIFY(meter->isVisible() && each->isVisible());
        QVERIFY(remote().speakerNetwork().isEmpty());

        // What the pages say with their requests, whether there's a sound or not.
        const auto report = [](int took) {
            return "GET /api/sound/none?format=opus&from=0&got=48000&size=36000&buffer=5000&misses=0&took="
                + QByteArray::number(took);
        };
        QTcpSocket quick, slow;
        send(quick, report(120), { });
        send(slow, report(350), { }, "speakerClient_02");
        QTRY_COMPARE(remote().speakerLoads().size(), 2);
        QCOMPARE(meter->value(), 35);
        QVERIFY(total->text().contains(QStringLiteral("35%")));
        QVERIFY(each->text().contains(QStringLiteral("12%")) && each->text().contains(QStringLiteral("35%")));
        QVERIFY(remote().speakerNetwork().value(QStringLiteral("hint")).toString().isEmpty());
        shoot(*panel, QStringLiteral("speakers-network"));

        const int height = panel->height();
        // The sound broke off once: that one's trouble, not the network's.
        QTcpSocket broke;
        send(broke, report(120).replace("misses=0", "misses=1"), { });
        QTRY_VERIFY(remote().speakerNetwork().value(QStringLiteral("strained")).toBool());
        QVERIFY(!remote().speakerNetwork().value(QStringLiteral("overloaded")).toBool());
        QVERIFY(remote().speakerNetwork().value(QStringLiteral("hint")).toString().contains(QStringLiteral("🦊")));
        const auto red = Theme::palette().danger.name();
        QVERIFY(!total->text().contains(red));
        QCOMPARE(each->text().count(red), 1);
        QCOMPARE(panel->height(), height);
        shoot(*panel, QStringLiteral("speakers-network-broke"));

        QTcpSocket choking;
        send(choking, report(2500), { }, "speakerClient_02");
        QTRY_VERIFY(remote().speakerNetwork().value(QStringLiteral("overloaded")).toBool());
        QVERIFY(total->text().contains(red));
        QCOMPARE(meter->value(), 100);
        const QString hint = remote().speakerNetwork().value(QStringLiteral("hint")).toString();
        QVERIFY(!hint.isEmpty());
        const auto labels = panel->findChildren<QLabel*>();
        QVERIFY(std::ranges::any_of(labels, [&](const QLabel* label) { return label->text() == hint; }));
        // It says so without jumping under the mouse.
        QCOMPARE(panel->height(), height);
        shoot(*panel, QStringLiteral("speakers-network-strained"));
        panel->close();
    }

    void speakerFormatIsChosenWhileSpeakersAreAllowed()
    {
        setAddresses({ QStringLiteral("192.168.1.5") });
        openPage();
        auto* format = host_->findChild<QComboBox*>(QStringLiteral("remoteSpeakerFormat"));
        QVERIFY(format && !format->isVisible());
        enabledCheck()->setChecked(true);
        remote().setSpeakersAllowed(true);
        QTRY_VERIFY(format->isVisible());
        QCOMPARE(format->currentData().toString(), QStringLiteral("opus"));
        format->setCurrentIndex(1);
        emit format->activated(1);
        QCOMPARE(remote().speakerFormat(), QStringLiteral("flac"));
        saveThemeShots(QStringLiteral("remote-format"));
        remote().setSpeakerFormat(QStringLiteral("opus"));
        QCOMPARE(format->currentIndex(), 0);
    }

    void speakersPanelLeadsToTheSettings()
    {
        remote().setEnabled(true);
        QPointer<Ui::SpeakersPanel> panel = new Ui::SpeakersPanel(remote());
        QSignalSpy asked(panel, &Ui::SpeakersPanel::settingsRequested);
        QWidget button;
        button.show();
        panel->popup(&button);
        auto* settings = panel->findChild<QPushButton*>(QStringLiteral("speakersSettings"));
        QVERIFY(settings != nullptr && settings->isVisible());
        settings->click();
        QTRY_COMPARE(asked.size(), 1);
        QTRY_VERIFY(panel.isNull());
    }

    void theCheckUnderTheMusicIsSwitchedOnByHand()
    {
        setAddresses({ QStringLiteral("192.168.1.5") });
        remote().setCalibrationCapture(std::make_unique<FakeMicrophone>());
        remote().setEnabled(true);
        remote().setSpeakersAllowed(true);
        QPointer<Ui::SpeakersPanel> panel = new Ui::SpeakersPanel(remote());
        QWidget button;
        button.show();
        panel->popup(&button);
        auto* check = panel->findChild<QCheckBox*>(QStringLiteral("speakerSyncCheck"));
        auto* hint = panel->findChild<QLabel*>(QStringLiteral("speakerSyncCheckHint"));
        QVERIFY(check != nullptr && hint != nullptr);
        QVERIFY(!check->isVisible());
        QTcpSocket events;
        send(events, "GET /api/events?animal=" + QUrl::toPercentEncoding(QStringLiteral("🦊")) + "&manual=1", { });
        QTRY_COMPARE(remote().clients(), 1);
        QTcpSocket join;
        send(join, "POST /api/speaker", R"({"on":true})");
        QTRY_VERIFY(check->isVisible());
        QVERIFY(!check->isChecked());
        QVERIFY(hint->text().isEmpty());
        check->click();
        QVERIFY(remote().syncCheck());
        QVERIFY(core_->settings().webRemoteSyncCheck());
        QVERIFY(!hint->text().isEmpty());
        shoot(*panel, QStringLiteral("speakers-sync-check"));
        check->click();
        QVERIFY(!remote().syncCheck());
        QVERIFY(hint->text().isEmpty());
        panel->close();
        QTRY_VERIFY(panel.isNull());
    }

    void theMicrophonesLevelIsSeenWhileAdjusting()
    {
        setAddresses({ QStringLiteral("192.168.1.5") });
        auto capture = std::make_unique<FakeMicrophone>();
        auto* microphone = capture.get();
        remote().setCalibrationCapture(std::move(capture));
        remote().setEnabled(true);
        remote().setSpeakersAllowed(true);
        QTcpSocket events;
        send(events, "GET /api/events?animal=" + QUrl::toPercentEncoding(QStringLiteral("🦊")) + "&manual=1", { });
        QTRY_COMPARE(remote().clients(), 1);
        QTcpSocket join;
        send(join, "POST /api/speaker", R"({"on":true,"formats":["flac"]})");
        QTRY_COMPARE(remote().speakers().size(), 2);

        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("silence.wav"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(FakeUpstream::silence(90, 48000, 2));
        file.close();
        auto& playback = core_->playback();
        playback.setOutput("null", 0);
        Track track { };
        track.id = QStringLiteral("silence");
        track.title = QStringLiteral("Silence");
        track.durationMs = 90000;
        playback.loadQueue({ { QStringLiteral("fake"), track, false, path } }, 0);
        QTRY_VERIFY(playback.audioPlayer().calibrationPosition());

        QPointer<Ui::SpeakersPanel> panel = new Ui::SpeakersPanel(remote());
        QWidget button;
        button.show();
        panel->popup(&button);
        auto* level = panel->findChild<QProgressBar*>(QStringLiteral("speakerMicrophoneLevel"));
        auto* adjust = panel->findChild<QPushButton*>(QStringLiteral("speakerCalibrate"));
        QVERIFY(level != nullptr && adjust != nullptr);
        QVERIFY(!level->isVisible());
        adjust->click();
        QTRY_VERIFY(level->isVisible());
        QCOMPARE(level->value(), 0);
        QTRY_VERIFY(remote().calibration().value(QStringLiteral("silent")).toBool());
        shoot(*panel, QStringLiteral("speakers-silent"));
        microphone->peak = 0.1f;
        QTRY_VERIFY(level->value() > 600);
        const auto waves = panel->findChildren<QWidget*>(QStringLiteral("speakerSignal"));
        QCOMPARE(waves.size(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(!waves[0]->toolTip().isEmpty() && !waves[1]->toolTip().isEmpty(), 15000);
        QVERIFY(waves[0]->toolTip() != waves[1]->toolTip());
        // The sliders show what is tried, and go back when it's called off.
        const auto volumes = panel->findChildren<QSlider*>(QStringLiteral("speakerVolume"));
        QCOMPARE(volumes.size(), 2);
        const auto tried = [&](int row) { return remote().speakers()[row].toMap().value(QStringLiteral("volume")).toInt(); };
        QTRY_VERIFY(tried(0) < 90);
        QTRY_COMPARE(volumes[0]->value(), tried(0));
        QCOMPARE(volumes[1]->value(), 100);
        shoot(*panel, QStringLiteral("speakers-hearing"));
        adjust->click();
        QVERIFY(!level->isVisible());
        QTRY_COMPARE(volumes[0]->value(), 100);
        QCOMPARE(core_->settings().webRemoteSpeakerTrim(), 100);

        // Under the music too, once it listens; on the player's button as well.
        auto* listening = panel->findChild<QWidget*>(QStringLiteral("speakerListening"));
        QVERIFY(listening != nullptr && !listening->isVisible());
        remote().setSyncCheck(true);
        QTRY_VERIFY_WITH_TIMEOUT(listening->isVisible(), 20000);
        QVERIFY(!level->isVisible());
        QTRY_VERIFY(listening->findChild<QProgressBar*>()->value() > 600);
        shoot(*panel, QStringLiteral("speakers-listening"));
        Ui::NowPlayingBar bar;
        auto* mark = bar.findChild<QLabel*>(QStringLiteral("microphoneMark"));
        QVERIFY(mark != nullptr);
        bar.setSpeakersState(true, true, { });
        QVERIFY(mark->isHidden());
        bar.setMicrophoneUse(remote().microphoneUse(), remote().microphoneUseText());
        QVERIFY(!mark->isHidden());
        QCOMPARE(mark->parentWidget()->toolTip(), remote().microphoneUseText());
        bar.resize(1100, bar.sizeHint().height());
        bar.show();
        shoot(bar, QStringLiteral("bar-listening"));
        remote().setSyncCheck(false);
        QTRY_VERIFY(!listening->isVisible());
        bar.setMicrophoneUse(remote().microphoneUse(), remote().microphoneUseText());
        QVERIFY(mark->isHidden());
        panel->close();
        QTRY_VERIFY(panel.isNull());
    }

private:
    class FakeMicrophone : public WebRemote::MicrophoneCapture {
    public:
        QVariantList devices() override { return { }; }
        // This device heard well, the guest barely over the noise.
        QString start(const QString&, double seconds) override
        {
            using Signal = WebRemote::CalibrationSignal;
            constexpr int rate = 48000;
            recording = { std::vector<float>(size_t(seconds * rate)), Playback::SoundTimeline::Clock::now(), rate, false };
            std::mt19937 random(57);
            std::normal_distribution<float> noise(0, 0.015f);
            for (float& sample : recording.samples)
                sample = noise(random);
            const Signal signal({ {}, {} });
            for (size_t frame = 0; frame < recording.samples.size(); ++frame) {
                const double at = double(frame) / rate - 0.3;
                recording.samples[frame] += float(0.8 * signal.value(0, at) + 0.04 * signal.value(1, at));
            }
            return { };
        }
        bool interrupted() const override { return false; }
        float takePeak() override { return peak; }
        Recording recorded() const override { return recording; }
        Recording stop() override { return { }; }
        float peak = 0;
        Recording recording;
    };

    // A picture of it in the dark theme, when asked for.
    static void shoot(QWidget& widget, const QString& name)
    {
        const QString dir = qEnvironmentVariable("CLOUDMUS_REMOTE_SHOTS");
        if (dir.isEmpty())
            return;
        const QString prevSheet = qApp->styleSheet();
        QApplication::setStyle(new Theme::CloudMusStyle(QStyleFactory::create(QStringLiteral("Fusion"))));
        Theme::setModeOverride(Theme::Mode::Dark);
        qApp->setStyleSheet(Theme::buildStyleSheet(Theme::Mode::Dark));
        QTest::qWait(150);
        widget.grab().save(dir + u'/' + name + QStringLiteral(".png"));
        Theme::setModeOverride(std::nullopt);
        qApp->setStyleSheet(prevSheet);
    }

    QVariantMap guest() { return remote().speakers().value(1).toMap(); }

    // A guest's request; the reply isn't read.
    void send(QTcpSocket& socket, const QByteArray& request, const QByteArray& body,
        const QByteArray& client = "speakerClient_01")
    {
        socket.setProxy(QNetworkProxy::NoProxy);
        const QByteArray bytes = request + " HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer "
            + core_->settings().webRemoteKey().toLatin1()
            + "\r\nX-CloudMus-Client: " + client + "\r\nContent-Type: application/json\r\nContent-Length: "
            + QByteArray::number(body.size()) + "\r\n\r\n" + body;
        connect(&socket, &QTcpSocket::connected, &socket, [&socket, bytes]() { socket.write(bytes); });
        socket.connectToHost(QHostAddress::LocalHost, quint16(remote().port()));
    }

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
        host_->setProperty("themedControls", true);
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
    void saveThemeShots(const QString& name = QStringLiteral("remote-page")) const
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
            host_->grab().save(dir + QLatin1Char('/') + name + QLatin1Char('-') + tag + QStringLiteral(".png"));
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
