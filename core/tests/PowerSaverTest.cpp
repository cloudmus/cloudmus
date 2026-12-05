#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <limits>

#include "PowerSaver.h"
#include "Settings.h"

namespace Tests {

using App::PowerSaver;

class PowerSaverTest : public QObject {
    Q_OBJECT

private slots:
    void defaults()
    {
        PowerSaver saver;
        QCOMPARE(saver.mode(), PowerSaver::Mode::Auto);
        QCOMPARE(saver.fps(), 5);
        QVERIFY(!saver.systemSaving());
        QVERIFY(!saver.active());
        QCOMPARE(saver.ambientIntervalMs(), 0);
        QCOMPARE(PowerSaver::fpsChoices(), (QList<int> { 2, 5, 10, 15, 30, 60 }));
        QCOMPARE(&PowerSaver::instance(), &PowerSaver::instance());
    }

    void active_data()
    {
        QTest::addColumn<PowerSaver::Mode>("mode");
        QTest::addColumn<bool>("systemSaving");
        QTest::addColumn<bool>("expected");
        QTest::newRow("off-normal") << PowerSaver::Mode::Off << false << false;
        QTest::newRow("off-saving") << PowerSaver::Mode::Off << true << false;
        QTest::newRow("on-normal") << PowerSaver::Mode::On << false << true;
        QTest::newRow("on-saving") << PowerSaver::Mode::On << true << true;
        QTest::newRow("auto-normal") << PowerSaver::Mode::Auto << false << false;
        QTest::newRow("auto-saving") << PowerSaver::Mode::Auto << true << true;
    }

    void active()
    {
        QFETCH(PowerSaver::Mode, mode);
        QFETCH(bool, systemSaving);
        QFETCH(bool, expected);
        PowerSaver saver;
        saver.setMode(mode);
        saver.setSystemSaving(systemSaving);
        QCOMPARE(saver.active(), expected);
        QCOMPARE(saver.ambientIntervalMs(), expected ? 200 : 0);
    }

    void intervals_data()
    {
        QTest::addColumn<int>("fps");
        QTest::addColumn<int>("interval");
        QTest::newRow("2") << 2 << 500;
        QTest::newRow("5") << 5 << 200;
        QTest::newRow("10") << 10 << 100;
        QTest::newRow("15") << 15 << 67;
        QTest::newRow("30") << 30 << 33;
        QTest::newRow("60") << 60 << 17;
    }

    void intervals()
    {
        QFETCH(int, fps);
        QFETCH(int, interval);
        PowerSaver saver;
        saver.setFps(fps);
        QCOMPARE(saver.ambientIntervalMs(), 0);
        QCOMPARE(saver.ambientInterval(16), 16);
        saver.setMode(PowerSaver::Mode::On);
        QCOMPARE(saver.ambientIntervalMs(), interval);
        QCOMPARE(saver.ambientInterval(16), interval);
        QCOMPARE(saver.ambientInterval(1000), 1000);
        saver.setMode(PowerSaver::Mode::Off);
        QCOMPARE(saver.ambientIntervalMs(), 0);
        QCOMPARE(saver.ambientInterval(16), 16);
    }

    void clampsFps_data()
    {
        QTest::addColumn<int>("input");
        QTest::addColumn<int>("expected");
        QTest::newRow("min") << std::numeric_limits<int>::min() << 1;
        QTest::newRow("zero") << 0 << 1;
        QTest::newRow("one") << 1 << 1;
        QTest::newRow("unlisted") << 7 << 7;
        QTest::newRow("listed") << 30 << 30;
        QTest::newRow("max") << std::numeric_limits<int>::max() << 1000;
    }

    void clampsFps()
    {
        QFETCH(int, input);
        QFETCH(int, expected);
        PowerSaver saver;
        saver.setFps(input);
        QCOMPARE(saver.fps(), expected);
    }

    void notifiesOnlyOnChanges()
    {
        PowerSaver saver;
        QSignalSpy spy(&saver, &PowerSaver::changed);
        saver.setMode(PowerSaver::Mode::Auto);
        saver.setFps(5);
        saver.setSystemSaving(false);
        QCOMPARE(spy.count(), 0);
        saver.setMode(PowerSaver::Mode::Off);
        QCOMPARE(spy.count(), 1);
        saver.setMode(PowerSaver::Mode::Off);
        QCOMPARE(spy.count(), 1);
        // The input properties remain observable even while inactive.
        saver.setSystemSaving(true);
        QCOMPARE(spy.count(), 2);
        saver.setSystemSaving(true);
        QCOMPARE(spy.count(), 2);
        saver.setFps(60);
        QCOMPARE(spy.count(), 3);
        saver.setFps(60);
        QCOMPARE(spy.count(), 3);
        saver.setMode(PowerSaver::Mode::Auto);
        QCOMPARE(spy.count(), 4);
        QVERIFY(saver.active());
        saver.setSystemSaving(false);
        QCOMPARE(spy.count(), 5);
        QVERIFY(!saver.active());
    }

    void settingsRoundTrip()
    {
        using Mode = Config::Settings::PowerSaverMode;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("config.ini"));
        {
            Config::Settings settings(path);
            QCOMPARE(settings.powerSaverMode(), Mode::Auto);
            QCOMPARE(settings.ambientFps(), 5);
        }
        for (Mode mode : { Mode::Off, Mode::On, Mode::Auto }) {
            for (int fps : PowerSaver::fpsChoices()) {
                {
                    Config::Settings settings(path);
                    settings.setPowerSaverMode(mode);
                    settings.setAmbientFps(fps);
                }
                Config::Settings loaded(path);
                QCOMPARE(loaded.powerSaverMode(), mode);
                QCOMPARE(loaded.ambientFps(), fps);
                QSettings raw(path, QSettings::IniFormat);
                QCOMPARE(raw.contains(QStringLiteral("power/saver")), mode != Mode::Auto);
                if (mode != Mode::Auto)
                    QCOMPARE(raw.value(QStringLiteral("power/saver")).toString(),
                        mode == Mode::On ? QStringLiteral("on") : QStringLiteral("off"));
                QCOMPARE(raw.contains(QStringLiteral("power/ambientFps")), fps != 5);
            }
        }
        QSettings raw(path, QSettings::IniFormat);
        raw.setValue(QStringLiteral("power/saver"), QStringLiteral("auto"));
        raw.sync();
        QCOMPARE(Config::Settings(path).powerSaverMode(), Mode::Auto);
        raw.setValue(QStringLiteral("power/saver"), QStringLiteral("unknown"));
        raw.sync();
        QCOMPARE(Config::Settings(path).powerSaverMode(), Mode::Auto);
    }
};

QObject* makePowerSaverTest() { return new PowerSaverTest; }

} // namespace Tests

#include "PowerSaverTest.moc"
