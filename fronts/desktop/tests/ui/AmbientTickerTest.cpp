#include <QComboBox>
#include <QEvent>
#include <QListView>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include "AmbientClock.h"
#include "CircularLoader.h"
#include "FrameClock.h"
#include "NowPlayingBar.h"
#include "PlaybackSampler.h"
#include "PowerSaver.h"
#include "Settings/BatteryPage.h"
#include "TestSupport.h"
#include "TrackListModel.h"
#include "TrackRowDelegate.h"

namespace Tests {
class AmbientTickerTest : public QObject {
    Q_OBJECT
private slots:
    void ambientTickersShareTheSameBeat()
    {
        auto& saver = Power::PowerSaver::instance();
        const auto mode = saver.mode();
        const int fps = saver.fps();
        const auto restore = qScopeGuard([&]() {
            saver.setMode(mode);
            saver.setFps(fps);
        });
        saver.setFps(5);
        saver.setMode(Power::PowerSaver::Mode::On);
        auto& clock = Power::AmbientClock::instance();
        QVERIFY(!clock.isRunning());
        int cycle = 0;
        QObject context;
        connect(&clock, &Power::AmbientClock::tick, &context, [&]() { ++cycle; });
        Ui::AmbientTicker first;
        Ui::AmbientTicker second;
        QList<int> firstCycles;
        QList<int> secondCycles;
        bool inFirstBatch = false;
        bool sameBatch = true;
        connect(&first, &Ui::AmbientTicker::frame, &context, [&]() {
            firstCycles.append(cycle);
            inFirstBatch = true;
            QTimer::singleShot(0, &context, [&]() { inFirstBatch = false; });
        });
        connect(&second, &Ui::AmbientTicker::frame, &context, [&]() {
            secondCycles.append(cycle);
            sameBatch = sameBatch && inFirstBatch;
        });
        first.start();
        QTest::qWait(70); // joining a running clock must not change its phase
        second.start();
        QTest::qWait(1000);
        QVERIFY(firstCycles.size() >= 4 && firstCycles.size() <= 6);
        QCOMPARE(firstCycles, secondCycles);
        QVERIFY(sameBatch);
        first.stop();
        QVERIFY(clock.isRunning());
        second.stop();
        QVERIFY(!clock.isRunning());
    }

    void positionReportsAreSampledOnTheCommonBeat()
    {
        auto& saver = Power::PowerSaver::instance();
        const auto mode = saver.mode();
        const int fps = saver.fps();
        const auto restore = qScopeGuard([&]() {
            saver.setMode(mode);
            saver.setFps(fps);
        });
        saver.setFps(5);
        saver.setMode(Power::PowerSaver::Mode::On);
        Power::PlaybackSampler pacer;
        Ui::NowPlayingBar bar;
        connect(&pacer, &Power::PlaybackSampler::positionReady, &bar, &Ui::NowPlayingBar::setPlaybackProgress);
        pacer.setPlaying(true);
        QSignalSpy positions(&pacer, &Power::PlaybackSampler::positionReady);
        QTimer reports;
        reports.setTimerType(Qt::PreciseTimer);
        int received = 0;
        connect(&reports, &QTimer::timeout, &pacer, [&]() {
            pacer.setPosition(++received * 20, 10000);
            pacer.setBuffered(5000 + received);
            if (received == 50)
                reports.stop();
        });
        reports.start(20);
        QTest::qWait(1100);
        QCOMPARE(received, 50);
        QVERIFY(positions.count() >= 4 && positions.count() <= 6);
        const int sampled = positions.count();
        pacer.seek(9000);
        QCOMPARE(positions.count(), sampled + 1);
        QCOMPARE(positions.last().at(0).toLongLong(), 9000);
        QTest::qWait(250);
        QCOMPARE(positions.count(), sampled + 1);
        pacer.setPosition(9100, 10000);
        pacer.setPlaying(false);
        QCOMPARE(positions.last().at(0).toLongLong(), 9100);
        pacer.resetTrack(20000);
        QCOMPARE(positions.last().at(0).toLongLong(), 0);
        QCOMPARE(positions.last().at(1).toLongLong(), 20000);
        saver.setMode(Power::PowerSaver::Mode::Off);
        positions.clear();
        pacer.setPosition(500, 20000);
        pacer.setPosition(600, 20000);
        QCOMPARE(positions.count(), 2);
    }

    void downloadReportsDoNotRepaintBetweenAmbientBeats()
    {
        auto& saver = Power::PowerSaver::instance();
        const auto mode = saver.mode();
        const int fps = saver.fps();
        const auto restore = qScopeGuard([&]() {
            saver.setMode(mode);
            saver.setFps(fps);
        });
        saver.setFps(5);
        saver.setMode(Power::PowerSaver::Mode::On);
        Ui::NowPlayingBar bar;
        bar.setDownloadState(true);
        bar.setDownloadsVisible(true);
        bar.show();
        QTest::qWait(100);
        auto* button = bar.findChild<QWidget*>(QStringLiteral("downloadButton"));
        QVERIFY(button);
        // The ring is what repaints, not the button under it.
        auto* ring = button->findChild<Ui::CircularLoader*>();
        QVERIFY(ring);
        struct PaintCounter : QObject {
            int paints = 0;
            bool eventFilter(QObject*, QEvent* event) override
            {
                if (event->type() == QEvent::Paint)
                    ++paints;
                return false;
            }
        } counter;
        ring->installEventFilter(&counter);
        bar.setDownloadActivity(true, 0.2);
        QTest::qWait(70);
        QCOMPARE(counter.paints, 0);
        QTimer reports;
        int received = 0;
        connect(&reports, &QTimer::timeout, &bar, [&]() {
            bar.setDownloadActivity(true, 0.2 + ++received * 0.01);
            if (received == 50)
                reports.stop();
        });
        QSignalSpy beats(&Power::AmbientClock::instance(), &Power::AmbientClock::tick);
        reports.start(20);
        QTest::qWait(1100);
        QCOMPARE(received, 50);
        QVERIFY(counter.paints >= 4);
        QVERIFY(counter.paints <= beats.count());
        QVERIFY(counter.paints <= 6);
    }

    void equalizerRunsOnlyWhileThePlayingRowNeedsFrames()
    {
        auto& saver = Power::PowerSaver::instance();
        const auto mode = saver.mode();
        const int fps = saver.fps();
        const auto restore = qScopeGuard([&]() {
            saver.setMode(mode);
            saver.setFps(fps);
        });
        saver.setFps(5);
        saver.setMode(Power::PowerSaver::Mode::On);
        ViewModel::TrackListModel model;
        Track track;
        track.id = QStringLiteral("track");
        track.title = QStringLiteral("Track");
        model.setTracks(QStringLiteral("source"), { track });
        QListView view;
        Ui::TrackRowDelegate delegate(nullptr, &view);
        view.setModel(&model);
        view.setItemDelegate(&delegate);
        delegate.setCurrentlyPlaying(QStringLiteral("source"), track.id);
        delegate.setPlaying(true);
        view.show();
        auto* ticker = delegate.findChild<Ui::AmbientTicker*>();
        QVERIFY(ticker);
        QSignalSpy frames(ticker, &Ui::AmbientTicker::frame);
        QTest::qWait(650);
        QVERIFY(ticker->isRunning());
        QVERIFY(frames.count() >= 2 && frames.count() <= 4);
        delegate.setPlaying(false);
        view.viewport()->update();
        QTest::qWait(450);
        QVERIFY(!ticker->isRunning());
        delegate.setPlaying(true);
        view.viewport()->update();
        QTRY_VERIFY(ticker->isRunning());
        view.hide();
        QTest::qWait(450);
        QVERIFY(!ticker->isRunning());
    }

    void batteryPageSavesAndAppliesTheSelectedModeAndRate()
    {
        auto& saver = Power::PowerSaver::instance();
        const auto mode = saver.mode();
        const int fps = saver.fps();
        const auto restore = qScopeGuard([&]() {
            saver.setMode(mode);
            saver.setFps(fps);
        });
        QTemporaryDir dir;
        Config::Settings settings(dir.filePath(QStringLiteral("config.ini")));
        Ui::Settings::BatteryPage page(settings);
        QVERIFY(!page.isDirty());
        QWidget host;
        page.createWidget(&host);
        const auto combos = host.findChildren<QComboBox*>();
        QCOMPARE(combos.size(), 2);
        QCOMPARE(combos[1]->count(), Power::PowerSaver::fpsChoices().size());
        combos[0]->setCurrentIndex(combos[0]->findData(int(Power::PowerSaver::Mode::On)));
        combos[1]->setCurrentIndex(combos[1]->findData(15));
        QVERIFY(page.isDirty());
        QVERIFY(await(page.apply()));
        QVERIFY(!page.isDirty());
        QCOMPARE(settings.powerSaverMode(), Power::PowerSaver::Mode::On);
        QCOMPARE(settings.ambientFps(), 15);
        QCOMPARE(saver.mode(), Power::PowerSaver::Mode::On);
        QCOMPARE(saver.fps(), 15);
    }

    void batteryPageSurvivesItsWidgetBeingDestroyed()
    {
        QTemporaryDir dir;
        Config::Settings settings(dir.filePath(QStringLiteral("config.ini")));
        Ui::Settings::BatteryPage page(settings);
        QWidget host;
        delete page.createWidget(&host);
        QVERIFY(!page.isDirty());
        QVERIFY(await(page.apply()));
        auto& saver = Power::PowerSaver::instance();
        const auto mode = saver.mode();
        const auto restore = qScopeGuard([&]() { saver.setMode(mode); });
        saver.setMode(mode == Power::PowerSaver::Mode::On ? Power::PowerSaver::Mode::Off : Power::PowerSaver::Mode::On);
    }

    void switchesClocksAndPreservesRunningState()
    {
        auto& saver = Power::PowerSaver::instance();
        const auto mode = saver.mode();
        const int fps = saver.fps();
        // Restore even when an assertion returns early.
        const auto restore = qScopeGuard([&]() {
            saver.setMode(mode);
            saver.setFps(fps);
        });
        Ui::DisplayAnimationDriver driver;
        driver.install();
        Ui::AmbientTicker ticker;
        QSignalSpy frames(&ticker, &Ui::AmbientTicker::frame);
        saver.setFps(5);
        saver.setMode(Power::PowerSaver::Mode::On);
        QVERIFY(!ticker.isRunning());
        ticker.start();
        QTest::qWait(1050);
        const int slow = frames.count();
        QVERIFY(slow >= 4 && slow <= 7);
        saver.setMode(Power::PowerSaver::Mode::Off);
        QVERIFY(ticker.isRunning());
        frames.clear();
        QTest::qWait(1050);
        QVERIFY(frames.count() > slow * 3);
        saver.setMode(Power::PowerSaver::Mode::On);
        frames.clear();
        QTest::qWait(650);
        QVERIFY(frames.count() >= 2 && frames.count() <= 4);
        ticker.stop();
        frames.clear();
        saver.setFps(10);
        saver.setMode(Power::PowerSaver::Mode::Off);
        QTest::qWait(100);
        QVERIFY(!ticker.isRunning());
        QCOMPARE(frames.count(), 0);
    }
};
QObject* makeAmbientTickerTest() { return new AmbientTickerTest; }
} // namespace Tests
#include "AmbientTickerTest.moc"
