#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "Introduction.h"
#include "Settings.h"

namespace Tests {

class IntroductionTest : public QObject {
    Q_OBJECT

private:
    QTemporaryDir dir_;

    QString configPath() const { return dir_.filePath(QStringLiteral("config.ini")); }

private slots:
    void init() { QFile::remove(configPath()); }

    void aNewInstallSeesItUntilClosed()
    {
        {
            Config::Settings settings(configPath());
            App::Introduction introduction(settings);
            introduction.openIfNew();
            QVERIFY(introduction.isOpen());
            // What the launch goes on to leave behind, the slides not closed.
            settings.setStarPromptUsage(1, QDate(2026, 12, 7));
        }
        {
            Config::Settings settings(configPath());
            App::Introduction introduction(settings);
            introduction.openIfNew();
            QVERIFY(introduction.isOpen());
            introduction.close();
            QVERIFY(!introduction.isOpen());
        }
        Config::Settings settings(configPath());
        App::Introduction introduction(settings);
        introduction.openIfNew();
        QVERIFY(!introduction.isOpen());
    }

    void anUpdateDoesNot()
    {
        Config::Settings settings(configPath());
        settings.setStarPromptUsage(1, QDate(2026, 12, 7));
        App::Introduction introduction(settings);
        introduction.openIfNew();
        QVERIFY(!introduction.isOpen());
        // From the menu it opens all the same.
        introduction.open();
        QVERIFY(introduction.isOpen());
    }

    void staysWithinTheSlides()
    {
        Config::Settings settings(configPath());
        App::Introduction introduction(settings);
        QSignalSpy changed(&introduction, &App::Introduction::currentChanged);
        introduction.open();
        introduction.previous();
        QCOMPARE(introduction.current(), 0);
        QCOMPARE(changed.count(), 0);
        for (int i = 0; i < 20; ++i)
            introduction.next();
        QVERIFY(introduction.onLast());
        QCOMPARE(changed.count(), 4);
        // Opened again, it starts over.
        introduction.close();
        introduction.open();
        QCOMPARE(introduction.current(), 0);
    }
};

QObject* makeIntroductionTest() { return new IntroductionTest; }

} // namespace Tests

#include "IntroductionTest.moc"
