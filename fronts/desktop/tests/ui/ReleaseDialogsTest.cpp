#include <QAction>
#include <QApplication>
#include <QDialogButtonBox>
#include <QPointer>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>

#include <functional>

#include "AboutDialog.h"
#include "Fonts.h"
#include "LottieSlideDeck.h"
#include "MainWindow.h"
#include "ReleaseNotesView.h"
#include "ReleaseSite.h"
#include "StyleSheet.h"
#include "Tokens.h"
#include "UpdateDialog.h"
#include "UpdateFlow.h"
#include "WhatsNewDialog.h"
#include "WindowHost.h"

namespace Tests {

namespace {

constexpr int kWaitMs = 10000;
// The smallest screen the dialogs are to fit.
constexpr QSize kScreen(1366, 768);

// A dialog that deletes itself when closed, which a stack's can't: the test
// owns it until then.
template <typename Dialog>
class Held {
public:
    template <typename... Args>
    explicit Held(Args&&... args)
        : dialog_(new Dialog(std::forward<Args>(args)...))
    {
    }
    ~Held() { delete dialog_.data(); }
    Dialog& operator*() const { return *dialog_; }

private:
    QPointer<Dialog> dialog_;
};

QString titleOf(const QVariantList& slides, int index)
{
    return slides.at(index).toMap().value(QStringLiteral("title")).toString();
}

// Every button of the dialog's own whole, and in it.
void verifyButtonsInSight(QDialog& dialog, const QList<QAbstractButton*>& buttons)
{
    QVERIFY(!buttons.isEmpty());
    for (QAbstractButton* button : buttons) {
        if (!button->isVisibleTo(&dialog))
            continue;
        QVERIFY(button->isEnabled());
        QVERIFY(dialog.rect().contains(QRect(button->mapTo(&dialog, QPoint(0, 0)), button->size())));
    }
}
void verifyButtonsInSight(Ui::UpdateDialog& dialog)
{
    verifyButtonsInSight(dialog, dialog.findChild<QDialogButtonBox*>()->buttons());
}
void verifyButtonsInSight(Ui::WhatsNewDialog& dialog)
{
    verifyButtonsInSight(dialog,
        { dialog.findChild<QPushButton*>(QStringLiteral("whatsNewBack")),
            dialog.findChild<QPushButton*>(QStringLiteral("whatsNewPrimary")) });
}

QPushButton* button(QWidget* parent, const char* name) { return parent->findChild<QPushButton*>(QLatin1String(name)); }

Ui::WhatsNewDialog* whatsNewOf(Ui::WindowHost& host) { return host.window()->findChild<Ui::WhatsNewDialog*>(); }
Ui::UpdateDialog* updateOf(Ui::WindowHost& host) { return host.window()->findChild<Ui::UpdateDialog*>(); }

} // namespace

class ReleaseDialogsTest : public QObject {
    Q_OBJECT

private:
    // Offered at 0.8.0, the notes and the slides of 1.0.0 with it.
    static void offer(App::DesktopCore& core)
    {
        QSignalSpy offered(&core.updateScreen(), &ViewModel::UpdateScreen::offered);
        core.updateScreen().check();
        QTRY_COMPARE_WITH_TIMEOUT(offered.count(), 1, kWaitMs);
    }

private slots:
    void theUpdateOffersTheSlidesAndThenTheNotes()
    {
        App::DesktopCore core;
        ReleaseSite site;
        site.use(core, QStringLiteral("0.8.0"));
        core.translator().setLanguage(QStringLiteral("en"));
        offer(core);
        QCOMPARE(core.updateScreen().slides().size(), site.slideCount());

        Held<Ui::UpdateDialog> held(core.updateScreen());
        Ui::UpdateDialog& dialog = *held;
        QSignalSpy steps(&core.updateScreen(), &ViewModel::UpdateScreen::stepTaken);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto* deck = dialog.findChild<Ui::LottieSlideDeck*>();
        auto* notes = dialog.findChild<Ui::ReleaseNotesView*>();
        QVERIFY(deck->isVisibleTo(&dialog));
        QVERIFY(deck->isAncestorOf(notes));
        QCOMPARE(deck->pageCount(), site.slideCount() + 1);
        QVERIFY(dialog.width() <= kScreen.width() && dialog.height() <= kScreen.height());

        // The two actions are in sight on every page; the slides' own buttons
        // go through them. Only the last page has been seen at the end.
        const auto slidesSeen = [&steps]() {
            return std::any_of(steps.cbegin(), steps.cend(),
                [](const QVariantList& step) { return step.first().toString() == QLatin1String("slides_seen"); });
        };
        for (int page = 0; page < deck->pageCount(); ++page) {
            QVERIFY(!slidesSeen());
            if (page > 0)
                QTest::mouseClick(button(deck, "slideDeckNext"), Qt::LeftButton);
            QCOMPARE(deck->current(), page);
            verifyButtonsInSight(dialog);
            QCOMPARE(button(deck, "slideDeckBack")->isVisibleTo(deck), page > 0);
            QCOMPARE(button(deck, "slideDeckNext")->isVisibleTo(deck), page < deck->pageCount() - 1);
            if (page == deck->pageCount() - 1) {
                QVERIFY(slidesSeen());
                QTRY_VERIFY(notes->isVisibleTo(deck));
                QCOMPARE(core.settings().highlightsSeenVersion(), QStringLiteral("1.0.0"));
            }
        }
        // Back to the first, and the notes are gone from view.
        for (int page = deck->pageCount() - 1; page > 0; --page)
            QTest::mouseClick(button(deck, "slideDeckBack"), Qt::LeftButton);
        QCOMPARE(deck->current(), 0);
        QTRY_VERIFY(!notes->isVisibleTo(deck));
    }

    // The language changes under the dialog: the same page, in the new words,
    // whole at the smallest size the dialog goes to.
    void everyLanguageFitsAtTheSmallestSize()
    {
        App::DesktopCore core;
        ReleaseSite site;
        site.use(core, QStringLiteral("0.8.0"));
        core.translator().setLanguage(QStringLiteral("en"));
        offer(core);
        Held<Ui::UpdateDialog> held(core.updateScreen());
        Ui::UpdateDialog& dialog = *held;
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto* deck = dialog.findChild<Ui::LottieSlideDeck*>();
        dialog.resize(1, 1);
        QVERIFY(deck->width() >= Ui::SlideDeck::minimumDeckSize().width());
        QVERIFY(deck->height() >= Ui::SlideDeck::minimumDeckSize().height());
        deck->goTo(2, /*animate=*/false);
        for (const QString& language : site.languages()) {
            core.translator().setLanguage(language);
            QCOMPARE(deck->current(), 2);
            QCOMPARE(deck->slides().size(), site.slideCount());
            for (int i = 0; i < site.slideCount(); ++i)
                QCOMPARE(deck->slides().at(i).title, titleOf(site.slides(language), i));
            QVERIFY2(deck->wordsFit(), qPrintable(language));
            QVERIFY(dialog.width() <= kScreen.width() && dialog.height() <= kScreen.height());
        }
    }

    void theOfferWaitsForAHiddenWindowUnlessAskedFor()
    {
        App::DesktopCore core;
        ReleaseSite site;
        site.use(core, QStringLiteral("0.8.0"));
        Ui::WindowHost host(core);
        Ui::UpdateFlow flow(core.updateScreen(), core.highlightsScreen(), host, core.analytics());

        // Found at startup, in the tray: it waits for the window.
        QSignalSpy offered(&core.updateScreen(), &ViewModel::UpdateScreen::offered);
        core.updateScreen().checkAutomatically();
        QTRY_COMPARE_WITH_TIMEOUT(offered.count(), 1, kWaitMs);
        QTest::qWait(300);
        QVERIFY(!updateOf(host));
        host.show();
        QTRY_VERIFY_WITH_TIMEOUT(updateOf(host) != nullptr && updateOf(host)->isVisible(), kWaitMs);
        updateOf(host)->reject();
        QTRY_VERIFY(!updateOf(host));

        // Asked for by hand: shown as it is.
        host.window()->hide();
        core.updateScreen().check();
        QTRY_VERIFY_WITH_TIMEOUT(updateOf(host) != nullptr && updateOf(host)->isVisible(), kWaitMs);
    }

    void theUpdateWithoutSlidesIsTheNotesAlone()
    {
        App::DesktopCore core;
        ReleaseSite site;
        site.withoutSlides();
        site.use(core, QStringLiteral("0.8.0"));
        offer(core);
        QVERIFY(core.updateScreen().slides().isEmpty());

        Held<Ui::UpdateDialog> held(core.updateScreen());
        Ui::UpdateDialog& dialog = *held;
        QSignalSpy steps(&core.updateScreen(), &ViewModel::UpdateScreen::stepTaken);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto* deck = dialog.findChild<Ui::LottieSlideDeck*>();
        auto* notes = dialog.findChild<Ui::ReleaseNotesView*>();
        QVERIFY(!deck->isVisibleTo(&dialog));
        QVERIFY(notes->isVisibleTo(&dialog));
        QCOMPARE(notes->parentWidget(), &dialog);
        QVERIFY(notes->toPlainText().contains(QStringLiteral("The web remote")));
        verifyButtonsInSight(dialog);
        QVERIFY(steps.isEmpty());
    }

    void whatsNewGoesThroughTheSlidesToTheNotes()
    {
        App::DesktopCore core;
        ReleaseSite site;
        site.use(core, QStringLiteral("1.0.0"));
        core.translator().setLanguage(QStringLiteral("en"));
        QSignalSpy steps(&core.highlightsScreen(), &ViewModel::HighlightsScreen::stepTaken);
        core.highlightsScreen().show();

        Held<Ui::WhatsNewDialog> held(core.highlightsScreen());
        Ui::WhatsNewDialog& dialog = *held;
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto* deck = dialog.findChild<Ui::LottieSlideDeck*>();
        QPushButton* back = button(&dialog, "whatsNewBack");
        QPushButton* primary = button(&dialog, "whatsNewPrimary");
        // Loading first: nothing to go through.
        QCOMPARE(primary->text(), QStringLiteral("Close"));
        QTRY_VERIFY_WITH_TIMEOUT(deck->isVisibleTo(&dialog), kWaitMs);
        QCOMPARE(deck->pageCount(), site.slideCount() + 1);
        QVERIFY(dialog.width() <= kScreen.width() && dialog.height() <= kScreen.height());

        const auto seen = [&steps]() {
            return std::count_if(steps.cbegin(), steps.cend(),
                [](const QVariantList& step) { return step.first().toString() == QLatin1String("seen"); });
        };
        for (int page = 0; page < deck->pageCount(); ++page) {
            QCOMPARE(deck->current(), page);
            QCOMPARE(seen(), page == deck->pageCount() - 1 ? 1 : 0);
            QCOMPARE(back->isVisibleTo(&dialog), page > 0);
            QCOMPARE(primary->text(), page == deck->pageCount() - 1 ? QStringLiteral("Done") : QStringLiteral("Next"));
            verifyButtonsInSight(dialog);
            if (page < deck->pageCount() - 1)
                QTest::mouseClick(primary, Qt::LeftButton);
        }
        QTest::mouseClick(back, Qt::LeftButton);
        QCOMPARE(deck->current(), deck->pageCount() - 2);
        QCOMPARE(primary->text(), QStringLiteral("Next"));
        QTest::mouseClick(primary, Qt::LeftButton);

        // The arrows go through them from the buttons, as on the slides of the
        // introduction.
        QTest::keyClick(primary, Qt::Key_Left);
        QCOMPARE(deck->current(), deck->pageCount() - 2);
        QTest::keyClick(back, Qt::Key_Right);
        QCOMPARE(deck->current(), deck->pageCount() - 1);

        // Done closes the screen, and its dialog with it.
        QTest::mouseClick(primary, Qt::LeftButton);
        QVERIFY(!core.highlightsScreen().open());
        QCOMPARE(seen(), 1);
    }

    void whatsNewKeepsItsPageAcrossALanguage()
    {
        App::DesktopCore core;
        ReleaseSite site;
        site.use(core, QStringLiteral("1.0.0"));
        core.translator().setLanguage(QStringLiteral("en"));
        core.highlightsScreen().show();
        Held<Ui::WhatsNewDialog> held(core.highlightsScreen());
        Ui::WhatsNewDialog& dialog = *held;
        dialog.show();
        auto* deck = dialog.findChild<Ui::LottieSlideDeck*>();
        QTRY_VERIFY_WITH_TIMEOUT(deck->isVisibleTo(&dialog), kWaitMs);
        dialog.resize(1, 1);
        deck->goTo(1, /*animate=*/false);
        QCOMPARE(dialog.page(), 1);
        for (const QString& language : site.languages()) {
            core.translator().setLanguage(language);
            QTRY_COMPARE(deck->slides().first().title, titleOf(site.slides(language), 0));
            QCOMPARE(dialog.page(), 1);
            QVERIFY2(deck->wordsFit(), qPrintable(language));
            QVERIFY(dialog.width() <= kScreen.width() && dialog.height() <= kScreen.height());
        }
    }

    void whatsNewWithoutSlidesIsTheNotesAlone()
    {
        App::DesktopCore core;
        ReleaseSite site;
        site.withoutSlides();
        site.use(core, QStringLiteral("1.0.0"));
        QSignalSpy steps(&core.highlightsScreen(), &ViewModel::HighlightsScreen::stepTaken);
        core.highlightsScreen().show();
        Held<Ui::WhatsNewDialog> held(core.highlightsScreen());
        Ui::WhatsNewDialog& dialog = *held;
        dialog.show();
        auto* notes = dialog.findChild<Ui::ReleaseNotesView*>();
        QTRY_VERIFY_WITH_TIMEOUT(notes->isVisibleTo(&dialog), kWaitMs);
        QVERIFY(notes->toPlainText().contains(QStringLiteral("The web remote")));
        QVERIFY(!button(&dialog, "whatsNewBack")->isVisibleTo(&dialog));
        QCOMPARE(button(&dialog, "whatsNewPrimary")->text(), QStringLiteral("Done"));
        // No slides, no being seen to the end.
        const auto seen = std::count_if(steps.cbegin(), steps.cend(),
            [](const QVariantList& step) { return step.first().toString() == QLatin1String("seen"); });
        QCOMPARE(seen, 0);
    }

    void whatsNewSaysWhyItHasNothing()
    {
        App::DesktopCore core;
        ReleaseSite site;
        site.use(core, QStringLiteral("not a version"));
        core.highlightsScreen().show();
        Held<Ui::WhatsNewDialog> held(core.highlightsScreen());
        Ui::WhatsNewDialog& dialog = *held;
        dialog.show();
        QCOMPARE(button(&dialog, "whatsNewPrimary")->text(), QStringLiteral("Close"));
        QVERIFY(!core.highlightsScreen().error().isEmpty());
        QVERIFY(!dialog.findChild<Ui::LottieSlideDeck*>()->isVisibleTo(&dialog));
    }

    // A check made in the About dialog: an update found takes its place, and
    // once put off it's in the menu and in the dialog.
    void theAboutDialogLeadsToTheUpdate()
    {
        App::DesktopCore core;
        ReleaseSite site;
        site.use(core, QStringLiteral("0.8.0"));
        Ui::WindowHost host(core);
        Ui::UpdateFlow flow(core.updateScreen(), core.highlightsScreen(), host, core.analytics());
        host.show();
        const auto action = [&host](const char* text) -> QAction* {
            for (QAction* candidate : host.window()->findChildren<QAction*>()) {
                if (candidate->text() == QLatin1String(text))
                    return candidate;
            }
            return nullptr;
        };
        QVERIFY(action("About CloudMus"));
        // The About dialog's exec() runs an event loop of its own: from in it.
        const auto inAbout = [&](const std::function<void(Ui::AboutDialog&)>& act) {
            QTimer::singleShot(100, host.window(), [&host, act]() {
                auto* about = host.window()->findChild<Ui::AboutDialog*>();
                QVERIFY(about);
                act(*about);
            });
            action("About CloudMus")->trigger();
        };
        inAbout([](Ui::AboutDialog& about) { button(&about, "aboutUpdates")->click(); });
        QVERIFY(!host.window()->aboutShown());
        QTRY_VERIFY_WITH_TIMEOUT(updateOf(host) != nullptr && updateOf(host)->isVisible(), kWaitMs);
        updateOf(host)->reject();
        QTRY_VERIFY(!updateOf(host));

#ifndef Q_OS_MACOS
        auto* update = host.window()->findChild<QAction*>(QStringLiteral("updatesAction"));
        QVERIFY(update->isVisible());
        QVERIFY(update->text().contains(QStringLiteral("1.0.0")));
        update->trigger();
        QTRY_VERIFY(updateOf(host) != nullptr && updateOf(host)->isVisible());
        updateOf(host)->reject();
        QTRY_VERIFY(!updateOf(host));
#endif
        inAbout([](Ui::AboutDialog& about) { button(&about, "aboutWhatsNew")->click(); });
        QTRY_VERIFY(whatsNewOf(host) != nullptr && whatsNewOf(host)->isVisible());
        whatsNewOf(host)->reject();
        QTRY_VERIFY(!whatsNewOf(host));
        inAbout([](Ui::AboutDialog& about) {
            QVERIFY(button(&about, "aboutUpdates")->text().contains(QStringLiteral("1.0.0")));
            button(&about, "aboutUpdates")->click();
        });
        QTRY_VERIFY(updateOf(host) != nullptr && updateOf(host)->isVisible());
    }

    void whatsNewAfterAnUpdateIsShownOnceWhenTheWindowIsUp()
    {
        App::DesktopCore core;
        ReleaseSite site;
        site.use(core, QStringLiteral("1.0.0"));
        Ui::WindowHost host(core);
        Ui::UpdateFlow flow(core.updateScreen(), core.highlightsScreen(), host, core.analytics());

        // In the tray: nothing is asked for until the window shows.
        QVERIFY(!host.window()->isVisible());
        flow.showWhatsNewAfterUpdate(false);
        QTest::qWait(300);
        QVERIFY(!core.highlightsScreen().open());
        QVERIFY(!whatsNewOf(host));

        host.show();
        QTRY_VERIFY_WITH_TIMEOUT(whatsNewOf(host) != nullptr && whatsNewOf(host)->isVisible(), kWaitMs);
        QTRY_VERIFY_WITH_TIMEOUT(whatsNewOf(host)->findChild<Ui::LottieSlideDeck*>()->isVisible(), kWaitMs);
        whatsNewOf(host)->reject();
        QTRY_VERIFY(!whatsNewOf(host));
        QVERIFY(!core.highlightsScreen().open());

        // Seen: not again, at the next start or a second ask.
        flow.showWhatsNewAfterUpdate(false);
        QTest::qWait(500);
        QVERIFY(!core.highlightsScreen().open());
        QVERIFY(!whatsNewOf(host));
    }

    void whatsNewAndAnOfferAreNeverOnTopOfEachOther()
    {
        App::DesktopCore core;
        // 1.0.0 is what's new; a made-up later version is what's offered.
        ReleaseSite site(QStringLiteral("1.0.0"), QStringLiteral("9.9.9"));
        site.use(core, QStringLiteral("1.0.0"));
        Ui::WindowHost host(core);
        Ui::UpdateFlow flow(core.updateScreen(), core.highlightsScreen(), host, core.analytics());
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(host.window()));

        // What's new first: the offer waits for it.
        flow.showWhatsNewAfterUpdate(false);
        QTRY_VERIFY_WITH_TIMEOUT(whatsNewOf(host) != nullptr && whatsNewOf(host)->isVisible(), kWaitMs);
        QSignalSpy offered(&core.updateScreen(), &ViewModel::UpdateScreen::offered);
        core.updateScreen().check();
        QTRY_COMPARE_WITH_TIMEOUT(offered.count(), 1, kWaitMs);
        QTest::qWait(300);
        QVERIFY(!updateOf(host));
        QVERIFY(whatsNewOf(host)->isVisible());
        whatsNewOf(host)->reject();
        QTRY_VERIFY_WITH_TIMEOUT(updateOf(host) != nullptr && updateOf(host)->isVisible(), kWaitMs);
        QVERIFY(!whatsNewOf(host));

        // And the offer first: What's New waits for the offer to be answered.
        core.highlightsScreen().show();
        QTest::qWait(500);
        QVERIFY(core.highlightsScreen().open());
        QVERIFY(!whatsNewOf(host));
        updateOf(host)->reject();
        QTRY_VERIFY_WITH_TIMEOUT(whatsNewOf(host) != nullptr && whatsNewOf(host)->isVisible(), kWaitMs);
        QVERIFY(!updateOf(host));
    }

    void theDialogsComeBackAfterANewWindowAtTheirPage()
    {
        App::DesktopCore core;
        ReleaseSite site(QStringLiteral("1.0.0"), QStringLiteral("9.9.9"));
        site.use(core, QStringLiteral("1.0.0"));
        Ui::WindowHost host(core);
        Ui::UpdateFlow flow(core.updateScreen(), core.highlightsScreen(), host, core.analytics());
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(host.window()));

        core.highlightsScreen().show();
        QTRY_VERIFY_WITH_TIMEOUT(whatsNewOf(host) != nullptr, kWaitMs);
        QTRY_VERIFY_WITH_TIMEOUT(whatsNewOf(host)->findChild<Ui::LottieSlideDeck*>()->isVisible(), kWaitMs);
        whatsNewOf(host)->findChild<Ui::LottieSlideDeck*>()->goTo(2, /*animate=*/false);
        QSignalSpy created(&host, &Ui::WindowHost::windowCreated);
        host.recreate();
        QVERIFY(created.wait(5000));
        QTRY_VERIFY_WITH_TIMEOUT(whatsNewOf(host) != nullptr && whatsNewOf(host)->isVisible(), kWaitMs);
        QCOMPARE(whatsNewOf(host)->page(), 2);
        whatsNewOf(host)->reject();
        QTRY_VERIFY(!whatsNewOf(host));

        // Offered, back at an earlier version.
        site.use(core, QStringLiteral("0.8.0"));
        offer(core);
        QTRY_VERIFY_WITH_TIMEOUT(updateOf(host) != nullptr && updateOf(host)->isVisible(), kWaitMs);
        updateOf(host)->findChild<Ui::LottieSlideDeck*>()->goTo(1, /*animate=*/false);
        host.recreate();
        QVERIFY(created.wait(5000));
        QTRY_VERIFY_WITH_TIMEOUT(updateOf(host) != nullptr && updateOf(host)->isVisible(), kWaitMs);
        QCOMPARE(updateOf(host)->page(), 1);
    }

    // The dialogs as they look, for a person to see: CLOUDMUS_SHOTS names the
    // folder for the pictures, CLOUDMUS_HIGHLIGHTS_SITE the real animations.
    void screenshots()
    {
        const QString shots = qEnvironmentVariable("CLOUDMUS_SHOTS");
        if (shots.isEmpty())
            QSKIP("CLOUDMUS_SHOTS names a folder for the pictures");
        Theme::registerApplicationFonts();
        Theme::applyGlobalStyleSheet(*qApp);
        const QString language = qEnvironmentVariable("CLOUDMUS_SHOTS_LANGUAGE", QStringLiteral("de"));
        App::DesktopCore core;
        ReleaseSite site(QStringLiteral("1.0.0"), QStringLiteral("9.9.9"));
        core.translator().setLanguage(QStringLiteral("en"));

        const auto shoot = [&](QDialog& dialog, Ui::LottieSlideDeck* deck, const QString& name) {
            QTest::qWait(700); // the glide, the background, a moment of the pictures' motion
            QVERIFY(dialog.grab().save(QStringLiteral("%1/%2.png").arg(shots, name)));
            Q_UNUSED(deck);
        };
        for (const bool dark : { false, true }) {
            Theme::setModeOverride(dark ? Theme::Mode::Dark : Theme::Mode::Light);
            const QString mode = dark ? QStringLiteral("dark") : QStringLiteral("light");
            for (const QString& size : { QStringLiteral("least"), QStringLiteral("open"), QStringLiteral("large") }) {
                const auto place = [&size](QDialog& dialog) {
                    dialog.show();
                    if (size == QLatin1String("least"))
                        dialog.resize(1, 1);
                    else if (size == QLatin1String("open"))
                        // What a screen of the least size gives it; this one's own is smaller.
                        dialog.resize(dialog.sizeHint().boundedTo(kScreen));
                    else if (size == QLatin1String("large"))
                        dialog.resize(kScreen.width() - 100, kScreen.height() - 100);
                };
                // The update offered at 0.8.0.
                site.use(core, QStringLiteral("0.8.0"));
                offer(core);
                core.translator().setLanguage(language);
                {
                    Held<Ui::UpdateDialog> held(core.updateScreen());
                    Ui::UpdateDialog& dialog = *held;
                    place(dialog);
                    auto* deck = dialog.findChild<Ui::LottieSlideDeck*>();
                    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
                    for (int page = 0; page < deck->pageCount(); ++page) {
                        deck->goTo(page, /*animate=*/false);
                        shoot(dialog, deck, QStringLiteral("update-%1-%2-%3").arg(mode, size).arg(page));
                    }
                }
                core.updateScreen().close();

                // What's new, at 1.0.0.
                site.use(core, QStringLiteral("1.0.0"));
                core.highlightsScreen().show();
                {
                    Held<Ui::WhatsNewDialog> held(core.highlightsScreen());
                    Ui::WhatsNewDialog& dialog = *held;
                    place(dialog);
                    auto* deck = dialog.findChild<Ui::LottieSlideDeck*>();
                    QTRY_VERIFY_WITH_TIMEOUT(deck->isVisibleTo(&dialog), kWaitMs);
                    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
                    for (int page = 0; page < deck->pageCount(); ++page) {
                        deck->goTo(page, /*animate=*/false);
                        shoot(dialog, deck, QStringLiteral("whatsnew-%1-%2-%3").arg(mode, size).arg(page));
                    }
                }
                core.highlightsScreen().close();
            }
            // Without slides, as today's.
            ReleaseSite bare(QStringLiteral("1.0.0"), QStringLiteral("9.9.9"));
            bare.withoutSlides();
            bare.use(core, QStringLiteral("0.8.0"));
            offer(core);
            {
                Held<Ui::UpdateDialog> held(core.updateScreen());
                Ui::UpdateDialog& dialog = *held;
                dialog.show();
                QVERIFY(QTest::qWaitForWindowExposed(&dialog));
                shoot(dialog, nullptr, QStringLiteral("update-%1-without-slides").arg(mode));
            }
            core.updateScreen().close();
            bare.use(core, QStringLiteral("1.0.0"));
            core.highlightsScreen().show();
            {
                Held<Ui::WhatsNewDialog> held(core.highlightsScreen());
                Ui::WhatsNewDialog& dialog = *held;
                dialog.show();
                QTRY_VERIFY_WITH_TIMEOUT(!core.highlightsScreen().loading(), kWaitMs);
                QVERIFY(QTest::qWaitForWindowExposed(&dialog));
                shoot(dialog, nullptr, QStringLiteral("whatsnew-%1-without-slides").arg(mode));
            }
            core.highlightsScreen().close();

            // While it loads, and when there's nothing to show.
            bare.use(core, QStringLiteral("1.0.0"));
            core.highlightsScreen().show();
            {
                Held<Ui::WhatsNewDialog> held(core.highlightsScreen());
                Ui::WhatsNewDialog& dialog = *held;
                dialog.show();
                QVERIFY(QTest::qWaitForWindowExposed(&dialog));
                QVERIFY(core.highlightsScreen().loading());
                QVERIFY(dialog.grab().save(QStringLiteral("%1/whatsnew-%2-loading.png").arg(shots, mode)));
            }
            core.highlightsScreen().close();
            bare.use(core, QStringLiteral("not a version"));
            core.highlightsScreen().show();
            {
                Held<Ui::WhatsNewDialog> held(core.highlightsScreen());
                Ui::WhatsNewDialog& dialog = *held;
                dialog.show();
                QVERIFY(QTest::qWaitForWindowExposed(&dialog));
                shoot(dialog, nullptr, QStringLiteral("whatsnew-%1-error").arg(mode));
            }
            core.highlightsScreen().close();
        }
    }
};

QObject* makeReleaseDialogsTest() { return new ReleaseDialogsTest; }

} // namespace Tests

#include "ReleaseDialogsTest.moc"
