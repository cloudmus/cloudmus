#include <QComboBox>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>

#include "PowerSaver.h"
#include "Settings.h"
#include "Settings/BatteryPage.h"
#include "TestSupport.h"

namespace Tests {

class BatteryPageTest : public QObject {
    Q_OBJECT

private slots:
    void opensWhileTheDialogAsksWhetherItsDirty()
    {
        // The dialog answers dirtyChanged by asking isDirty(): filling in the
        // boxes must not ask it while one of them doesn't exist yet.
        QTemporaryDir dir;
        Config::Settings settings(dir.filePath(QStringLiteral("config.ini")));
        Ui::Settings::BatteryPage page(settings);
        int asked = 0;
        connect(&page, &Ui::Settings::Page::dirtyChanged, this, [&]() {
            page.isDirty();
            ++asked;
        });
        QWidget host;
        page.createWidget(&host);
        QVERIFY(!page.isDirty());
        QCOMPARE(asked, 0);
        auto boxes = host.findChildren<QComboBox*>();
        QCOMPARE(boxes.size(), 2);
        boxes.at(1)->setCurrentIndex(0);
        QVERIFY(asked > 0);
        QVERIFY(page.isDirty());
    }

    void appliesToTheSettingsAndTheSaver()
    {
        auto& saver = App::PowerSaver::instance();
        const auto restore = qScopeGuard([&, mode = saver.mode(), fps = saver.fps()]() {
            saver.setMode(mode);
            saver.setFps(fps);
        });
        QTemporaryDir dir;
        Config::Settings settings(dir.filePath(QStringLiteral("config.ini")));
        Ui::Settings::BatteryPage page(settings);
        QWidget host;
        page.createWidget(&host);
        auto boxes = host.findChildren<QComboBox*>();
        boxes.at(0)->setCurrentIndex(boxes.at(0)->findData(int(Config::Settings::PowerSaverMode::On)));
        boxes.at(1)->setCurrentIndex(boxes.at(1)->findData(30));
        QVERIFY(await(page.apply()));
        QCOMPARE(settings.powerSaverMode(), Config::Settings::PowerSaverMode::On);
        QCOMPARE(settings.ambientFps(), 30);
        QCOMPARE(saver.mode(), App::PowerSaver::Mode::On);
        QCOMPARE(saver.fps(), 30);
    }
};

QObject* makeBatteryPageTest() { return new BatteryPageTest; }

} // namespace Tests

#include "BatteryPageTest.moc"
