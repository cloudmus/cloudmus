#include <QAbstractButton>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTest>

#include "AboutDialog.h"
#include "AudioPulse.h"
#include "LogoSound.h"
#include "CloudsBackdrop.h"
#include "People.h"
#include "Fonts.h"
#include "Settings.h"
#include "SpriteAnimation.h"
#include "StyleSheet.h"
#include "UpdateChecker.h"
#include "UpdateScreen.h"

namespace Tests {

namespace {
// The logo's sound, never sounding: the views only.
ViewModel::LogoSound::Player silentLogo() { return { []() { }, []() { return -1.0; } }; }

struct Updates {
    Config::Settings settings;
    Update::UpdateChecker checker { settings };
    ViewModel::UpdateScreen screen { checker };
};
}

class AboutDialogTest : public QObject {
    Q_OBJECT

private slots:
    void theCloudsCoverTheDialogAndRunOnlyWhileItIsShown()
    {
        ViewModel::AudioPulse pulse({ [](bool) { }, []() { return QVector<Playback::LevelReading> { }; } });
        ViewModel::LogoSound sound(silentLogo());
        Updates updates;
        Ui::AboutDialog dialog(pulse, sound, updates.screen);
        auto* backdrop = dialog.findChild<Ui::CloudsBackdrop*>();
        QVERIFY(backdrop);
        QVERIFY(!pulse.isActive());

        dialog.show();
        QTest::qWait(60);
        QCOMPARE(backdrop->geometry(), dialog.rect());
        QVERIFY(pulse.isActive());

        dialog.resize(dialog.width() + 80, dialog.height() + 40);
        QTest::qWait(30);
        QCOMPARE(backdrop->geometry(), dialog.rect());

        dialog.hide();
        QVERIFY(!pulse.isActive()); // a closed dialog costs nothing
    }

    // Authors and contributors, a card each: the name, the email, the page.
    void peopleHaveCards()
    {
        const QList<About::Person> authors = About::authors();
        const QList<About::Person> contributors = About::contributors();
        QVERIFY(!authors.isEmpty());
        QVERIFY(!contributors.isEmpty());
        QCOMPARE(About::shownUrl(QStringLiteral("https://github.com/derfenix")), QStringLiteral("github.com/derfenix"));

        ViewModel::AudioPulse pulse({ [](bool) { }, []() { return QVector<Playback::LevelReading> { }; } });
        ViewModel::LogoSound sound(silentLogo());
        Updates updates;
        Ui::AboutDialog dialog(pulse, sound, updates.screen);
        dialog.show();
        const auto check = [&dialog](const QString& pageName, const QList<About::Person>& people) {
            auto* page = dialog.findChild<QWidget*>(pageName);
            QVERIFY(page);
            const QList<QFrame*> cards = page->findChildren<QFrame*>(QStringLiteral("personCard"));
            QCOMPARE(cards.size(), people.size());
            for (int i = 0; i < people.size(); ++i) {
                QStringList texts;
                for (QLabel* label : cards[i]->findChildren<QLabel*>())
                    texts.append(label->text());
                const QString all = texts.join(QLatin1Char('\n'));
                QVERIFY(all.contains(people[i].name));
                QVERIFY(all.contains(QStringLiteral("mailto:") + people[i].email));
                QVERIFY(all.contains(About::shownUrl(people[i].url)));
                // The person icon, then the lines.
                QVERIFY(!cards[i]->findChildren<QLabel*>().first()->pixmap().isNull());
            }
        };
        check(QStringLiteral("authorsGroup"), authors);
        check(QStringLiteral("contributorsGroup"), contributors);

        QAbstractButton* tab = nullptr;
        for (QAbstractButton* button : dialog.findChildren<QAbstractButton*>()) {
            if (button->text() == QLatin1String("Authors"))
                tab = button;
        }
        QVERIFY(tab);
        tab->click();
        QCOMPARE(dialog.findChild<QStackedWidget*>()->currentWidget()->objectName(), QStringLiteral("peoplePage"));
    }

    // A tab picked slides in over the one left: snapshots move meanwhile, the
    // live pages hidden, and once it's over the page picked is there to use.
    // Picked again before that, the last one picked wins.
    void tabsSlideIntoPlace()
    {
        ViewModel::AudioPulse pulse({ [](bool) { }, []() { return QVector<Playback::LevelReading> { }; } });
        ViewModel::LogoSound sound(silentLogo());
        Updates updates;
        Ui::AboutDialog dialog(pulse, sound, updates.screen);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto* pages = dialog.findChild<QStackedWidget*>();
        QVERIFY(pages);
        const auto tabNamed = [&dialog](const char* text) -> QAbstractButton* {
            for (QAbstractButton* button : dialog.findChildren<QAbstractButton*>()) {
                if (button->text() == QLatin1String(text))
                    return button;
            }
            return nullptr;
        };
        QVERIFY(tabNamed("License") && tabNamed("Authors"));

        tabNamed("License")->click();
        QVERIFY(!pages->isVisible()); // the snapshots move
        QCOMPARE(pages->currentIndex(), 3);
        QTRY_VERIFY(pages->isVisible());

        tabNamed("Authors")->click();
        QTest::qWait(60);
        tabNamed("License")->click(); // back again, halfway
        QVERIFY(!pages->isVisible());
        QTRY_VERIFY(pages->isVisible());
        QCOMPARE(pages->currentIndex(), 3);
    }

    // The window takes the height of the tab picked over a moment, not at once:
    // taller for Technologies (seven rows), then back to the short Overview.
    void theWindowGrowsAndShrinksToTheTab()
    {
        ViewModel::AudioPulse pulse({ [](bool) { }, []() { return QVector<Playback::LevelReading> { }; } });
        ViewModel::LogoSound sound(silentLogo());
        Updates updates;
        Ui::AboutDialog dialog(pulse, sound, updates.screen);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        const auto tabNamed = [&dialog](const char* text) -> QAbstractButton* {
            for (QAbstractButton* button : dialog.findChildren<QAbstractButton*>()) {
                if (button->text() == QLatin1String(text))
                    return button;
            }
            return nullptr;
        };
        QVERIFY(tabNamed("Technologies") && tabNamed("Overview"));
        const auto* pages = dialog.findChild<QStackedWidget*>();
        QVERIFY(pages);

        // The heights seen from the click until it settles, a few ms apart.
        const auto heightsAfterClick = [&](const char* tab) {
            QList<int> heights { dialog.height() };
            tabNamed(tab)->click();
            for (int i = 0; i < 40; ++i) {
                heights.append(dialog.height());
                QTest::qWait(10);
            }
            return heights;
        };

        const int shortHeight = dialog.height();
        const QList<int> growing = heightsAfterClick("Technologies");
        const int tallHeight = dialog.height();
        QVERIFY2(tallHeight > shortHeight + 100, "Technologies is taller than Overview");
        QTRY_VERIFY(pages->isVisible());
        // On the way: more than one step between, never back, never past.
        QSet<int> between;
        for (int i = 1; i < growing.size(); ++i) {
            QVERIFY2(growing[i] >= growing[i - 1], "grows, doesn't wobble");
            QVERIFY(growing[i] <= tallHeight);
            if (growing[i] > shortHeight && growing[i] < tallHeight)
                between.insert(growing[i]);
        }
        QVERIFY2(between.size() >= 3, qPrintable(QString::number(between.size())));
        // Settled: the minimum is the page's again, below which it can't be squeezed.
        QCOMPARE(dialog.height(), tallHeight);
        QVERIFY(dialog.minimumHeight() > 1);

        const QList<int> shrinking = heightsAfterClick("Overview");
        QTRY_COMPARE(dialog.height(), shortHeight);
        between.clear();
        for (int i = 1; i < shrinking.size(); ++i) {
            QVERIFY2(shrinking[i] <= shrinking[i - 1], "shrinks, doesn't wobble");
            if (shrinking[i] < tallHeight && shrinking[i] > shortHeight)
                between.insert(shrinking[i]);
        }
        QVERIFY2(between.size() >= 3, qPrintable(QString::number(between.size())));

        // Another tab picked before it's there: on from where it is, to the new one.
        tabNamed("Technologies")->click();
        QTest::qWait(80);
        const int midway = dialog.height();
        QVERIFY(midway > shortHeight && midway < tallHeight);
        tabNamed("Overview")->click();
        QTRY_COMPARE(dialog.height(), shortHeight);
        QTRY_VERIFY(pages->isVisible());
    }

    // For looking at them: CLOUDMUS_SHOTS=<directory>.
    void looks()
    {
        const QString dir = qEnvironmentVariable("CLOUDMUS_SHOTS");
        if (dir.isEmpty())
            QSKIP("CLOUDMUS_SHOTS names a folder for the pictures");
        Theme::registerApplicationFonts();
        Theme::applyGlobalStyleSheet(*qApp);
        ViewModel::AudioPulse pulse({ [](bool) { }, []() { return QVector<Playback::LevelReading> { }; } });
        ViewModel::LogoSound sound(silentLogo());
        Updates updates;
        Ui::AboutDialog dialog(pulse, sound, updates.screen);
        dialog.show();
        for (const char* name : { "Overview", "Authors", "Technologies", "License" }) {
            for (QAbstractButton* tab : dialog.findChildren<QAbstractButton*>()) {
                if (tab->text() == QLatin1String(name))
                    tab->click();
            }
            QTest::qWait(600);
            QVERIFY(dialog.grab().save(QStringLiteral("%1/about-%2.png").arg(dir, QLatin1String(name))));
            if (auto* scroll = qobject_cast<QScrollArea*>(dialog.findChild<QStackedWidget*>()->currentWidget())) {
                // Too long for the window, in the middle of it.
                const int height = dialog.height();
                dialog.resize(dialog.width(), height - 120);
                scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum() / 2);
                QTest::qWait(400);
                QVERIFY(dialog.grab().save(QStringLiteral("%1/about-%2-scrolled.png").arg(dir, QLatin1String(name))));
                dialog.resize(dialog.width(), height);
            }
        }
    }

    // Opens on the overview. Its rows lead on: What's New and the introduction
    // take the dialog's place, a check for updates is answered in it.
    void theOverviewLeadsOn()
    {
        ViewModel::AudioPulse pulse({ [](bool) { }, []() { return QVector<Playback::LevelReading> { }; } });
        ViewModel::LogoSound sound(silentLogo());
        Updates updates;
        Ui::AboutDialog dialog(pulse, sound, updates.screen);
        dialog.show();
        QCOMPARE(dialog.findChild<QStackedWidget*>()->currentWidget()->objectName(), QStringLiteral("overviewPage"));
        const auto button = [&dialog](const char* name) { return dialog.findChild<QPushButton*>(QLatin1String(name)); };

        QSignalSpy check(&dialog, &Ui::AboutDialog::checkForUpdatesRequested);
        button("aboutUpdates")->click();
        QCOMPARE(check.size(), 1);
        QVERIFY(dialog.isVisible());
        updates.screen.reportStoreCheck(QStringLiteral("no way there"), true);
        auto* status = dialog.findChild<QLabel*>(QStringLiteral("aboutUpdateStatus"));
        QVERIFY(status->text().contains(QStringLiteral("no way there")));
        // A long one is whole, on as many lines as it takes: the window grows,
        // and can't be squeezed to cut it.
        const auto whole = [status]() { return status->height() >= status->heightForWidth(status->width()); };
        const int before = dialog.height();
        updates.screen.reportStoreCheck(QStringLiteral("no way there ").repeated(20), true);
        QTRY_VERIFY(dialog.height() > before);
        QTRY_VERIFY(whole());
        QTest::qWait(400); // the window has settled
        dialog.resize(dialog.width(), 1);
        QTRY_VERIFY(whole());
        if (const QString dir = qEnvironmentVariable("CLOUDMUS_SHOTS"); !dir.isEmpty())
            dialog.grab().save(dir + QStringLiteral("/about-long.png"));

        QSignalSpy whatsNew(&dialog, &Ui::AboutDialog::whatsNewRequested);
        button("aboutWhatsNew")->click();
        QCOMPARE(whatsNew.size(), 1);
        QVERIFY(!dialog.isVisible());
        QVERIFY(updates.screen.checkHeading().isEmpty()); // told: not again elsewhere
        dialog.show();
        QSignalSpy introduction(&dialog, &Ui::AboutDialog::introductionRequested);
        button("aboutIntroduction")->click();
        QCOMPARE(introduction.size(), 1);
        QVERIFY(!dialog.isVisible());
    }

    // Technologies, each by its logo; the AI agents wave, but only while their
    // tab is shown.
    void theTechnologiesTabHasLogosAndWavingAgents()
    {
        ViewModel::AudioPulse pulse({ [](bool) { }, []() { return QVector<Playback::LevelReading> { }; } });
        ViewModel::LogoSound sound(silentLogo());
        Updates updates;
        Ui::AboutDialog dialog(pulse, sound, updates.screen);
        dialog.show();
        const QList<Ui::SpriteAnimation*> mascots = dialog.findChildren<Ui::SpriteAnimation*>();
        QCOMPARE(mascots.size(), 2);
        QVERIFY(!mascots.first()->isVisible());
        QAbstractButton* tab = nullptr;
        for (QAbstractButton* button : dialog.findChildren<QAbstractButton*>()) {
            if (button->text() == QLatin1String("Technologies"))
                tab = button;
        }
        QVERIFY(tab);
        tab->click();
        QTRY_VERIFY(mascots.first()->isVisible()); // once it has slid in
        const int first = mascots.first()->frame();
        QTRY_VERIFY(mascots.first()->frame() != first);
        auto* shown = dialog.findChild<QStackedWidget*>()->currentWidget();
        bool claude = false;
        bool codex = false;
        for (QLabel* label : shown->findChildren<QLabel*>()) {
            claude = claude || label->text().contains(QLatin1String(">Claude</a>"));
            codex = codex || label->text().contains(QLatin1String(">Codex</a>"));
        }
        QVERIFY(claude && codex);
        int logos = 0;
        for (QLabel* label : shown->findChildren<QLabel*>(QStringLiteral("technologyLogo"))) {
            QVERIFY(!label->pixmap().isNull());
            ++logos;
        }
        QCOMPARE(logos, 6);
    }
};

QObject* makeAboutDialogTest() { return new AboutDialogTest; }

} // namespace Tests

#include "AboutDialogTest.moc"
