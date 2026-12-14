#include <QApplication>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>

#include "DesktopCore.h"
#include "IntroductionOverlay.h"
#include "MainWindow.h"
#include "WindowHost.h"

namespace Tests {

class IntroductionOverlayTest : public QObject {
    Q_OBJECT

private:
    static Ui::IntroductionOverlay* overlayOf(Ui::WindowHost& host)
    {
        return host.window()->findChild<Ui::IntroductionOverlay*>();
    }
    static QPushButton* button(QWidget* overlay, const char* name)
    {
        return overlay->findChild<QPushButton*>(QLatin1String(name));
    }

private slots:
    void goesThroughTheSlides()
    {
        App::DesktopCore core;
        core.introduction().open();
        Ui::WindowHost host(core);
        host.show();
        QVERIFY(QTest::qWaitForWindowActive(host.window()));
        Ui::IntroductionOverlay* overlay = overlayOf(host);
        QVERIFY(overlay->isVisible());
        QCOMPARE(overlay->geometry(), host.window()->rect());
        QPushButton* next = button(overlay, "introductionNext");
        QPushButton* skip = button(overlay, "introductionSkip");
        QTRY_VERIFY(next->hasFocus());

        // By the button, the arrows and Enter.
        QTest::mouseClick(next, Qt::LeftButton);
        QCOMPARE(core.introduction().current(), 1);
        QTest::keyClick(next, Qt::Key_Right);
        QCOMPARE(core.introduction().current(), 2);
        QTest::keyClick(next, Qt::Key_Left);
        QCOMPARE(core.introduction().current(), 1);
        QVERIFY(next->hasFocus());
        QTest::keyClick(next, Qt::Key_Return);
        QCOMPARE(core.introduction().current(), 2);

        // Tab stays on the slides.
        for (int i = 0; i < 4; ++i) {
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
            QVERIFY(overlay->isAncestorOf(QApplication::focusWidget()));
        }
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Backtab);
        QVERIFY(skip->hasFocus());
        next->setFocus();

        // The last one's button closes them, and leads to the sidebar.
        core.introduction().goTo(4);
        QCOMPARE(next->text(), QStringLiteral("Get started"));
        QCOMPARE(skip->text(), QStringLiteral("Not now"));
        QSignalSpy started(overlay, &Ui::IntroductionOverlay::started);
        QTest::keyClick(next, Qt::Key_Right);
        QVERIFY(core.introduction().isOpen());
        QTest::mouseClick(next, Qt::LeftButton);
        QCOMPARE(started.count(), 1);
        QVERIFY(!core.introduction().isOpen());
        QTRY_VERIFY(QApplication::focusWidget() != nullptr
            && QApplication::focusWidget()->objectName() == QLatin1String("sidebarView"));
        QVERIFY(!overlay->isVisible());

        // Asked for again; Escape closes it.
        core.introduction().open();
        QTRY_VERIFY(next->hasFocus());
        QCOMPARE(core.introduction().current(), 0);
        QTest::keyClick(next, Qt::Key_Escape);
        QTRY_VERIFY(!overlay->isVisible());
        QVERIFY(!core.introduction().isOpen());
    }

    void aNewWindowKeepsTheSlide()
    {
        App::DesktopCore core;
        core.introduction().open();
        Ui::WindowHost host(core);
        host.show();
        core.introduction().goTo(2);
        QSignalSpy created(&host, &Ui::WindowHost::windowCreated);
        host.recreate();
        QVERIFY(created.wait(5000));
        QVERIFY(overlayOf(host)->isVisible());
        QCOMPARE(core.introduction().current(), 2);
    }

    void movesOnlyOnScreen()
    {
        App::DesktopCore core;
        core.introduction().open();
        Ui::WindowHost host(core);
        host.show();
        QVERIFY(QTest::qWaitForWindowActive(host.window()));
        QVERIFY(overlayOf(host)->isMoving());
        host.window()->hide();
        QVERIFY(!overlayOf(host)->isMoving());
    }

    void fits_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::newRow("usual") << QSize(960, 640);
        QTest::newRow("narrow") << QSize(640, 760);
        QTest::newRow("large") << QSize(1920, 1080);
        QTest::newRow("low") << QSize(700, 400);
        // No smaller than fits.
        QTest::newRow("least") << QSize(1, 1);
        QTest::newRow("least, narrow") << QSize(1, 800);
    }

    // Up, they hold the window to a size they fit in; gone, it's free again.
    void holdsTheWindowToASize()
    {
        App::DesktopCore core;
        Ui::WindowHost host(core);
        host.window()->resize(1, 1);
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(host.window()));
        const QSize least = host.window()->size();
        core.introduction().open();
        QTRY_VERIFY(overlayOf(host)->isVisible());
        QVERIFY(host.window()->height() > least.height());
        QCOMPARE(overlayOf(host)->size(), host.window()->size());
        QVERIFY(overlayOf(host)->wordsFit());
        core.introduction().close();
        QTRY_VERIFY(!overlayOf(host)->isVisible());
        host.window()->resize(1, 1);
        QTRY_COMPARE(host.window()->size(), least);
    }

    // Every word over the dots, the buttons whole. (English alone: the tests
    // carry no translations.)
    void fits()
    {
        QFETCH(QSize, size);
        App::DesktopCore core;
        core.introduction().open();
        Ui::WindowHost host(core);
        host.window()->resize(size);
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(host.window()));
        Ui::IntroductionOverlay* overlay = overlayOf(host);
        QVERIFY(overlay->wordsFit());
        const QString shots = qEnvironmentVariable("CLOUDMUS_SHOTS");
        for (int i = 0; i < 5; ++i) {
            core.introduction().goTo(i);
            const QPushButton* next = button(overlay, "introductionNext");
            QVERIFY(overlay->rect().contains(next->geometry()));
            QVERIFY(next->width() >= next->sizeHint().width());
            QVERIFY(overlay->rect().contains(button(overlay, "introductionSkip")->geometry()));
            if (!shots.isEmpty()) {
                QTest::qWait(1500); // the glide, and a moment of the picture's motion
                host.window()->grab().save(
                    QStringLiteral("%1/%2-%3.png").arg(shots, QLatin1String(QTest::currentDataTag())).arg(i));
            }
        }
    }
};

QObject* makeIntroductionOverlayTest() { return new IntroductionOverlayTest; }

} // namespace Tests

#include "IntroductionOverlayTest.moc"
