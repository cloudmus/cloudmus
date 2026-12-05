#include <QApplication>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>

#include "HoldToQuit.h"

namespace Tests {

class HoldToQuitTest : public QObject {
    Q_OBJECT

private:
    // The hint window, once shown. Not parented (a top-level popup), and
    // earlier tests' hints are only hidden, not gone — so it's the
    // visible one that counts, not the first found by name.
    static QWidget* visibleHint()
    {
        for (QWidget* widget : QApplication::topLevelWidgets())
            if (widget->objectName() == QStringLiteral("holdToQuitHint") && widget->isVisible())
                return widget;
        return nullptr;
    }

    // A shown window, as the real app has when the key is held: the hint
    // anchors to the active one.
    static void showAnchor()
    {
        static QPushButton* button = nullptr;
        if (button == nullptr) {
            button = new QPushButton(QStringLiteral("x"));
            button->show();
        }
        QVERIFY(QTest::qWaitForWindowExposed(button));
    }

private slots:
    // Letting go before the hold is up quits nothing: the hint fades away
    // and the timer, stopped with the release, never fires.
    void releasedEarlyQuitsNothing()
    {
        Ui::HoldToQuit holdToQuit;
        QSignalSpy quitRequested(&holdToQuit, &Ui::HoldToQuit::quitRequested);
        showAnchor();

        holdToQuit.pressed();
        QTRY_VERIFY(visibleHint() != nullptr);
        holdToQuit.released();
        QTRY_VERIFY(visibleHint() == nullptr);
        // Past what the full hold would have been: had the timer not
        // stopped with the release, it would have fired by now.
        QTest::qWait(1200);
        QCOMPARE(quitRequested.count(), 0);
    }

    // The deactivation path (a click in another app — the key-up never
    // arrives): same ending, without the release.
    void cancelEndsTheHold()
    {
        Ui::HoldToQuit holdToQuit;
        QSignalSpy quitRequested(&holdToQuit, &Ui::HoldToQuit::quitRequested);
        showAnchor();

        holdToQuit.pressed();
        QTRY_VERIFY(visibleHint() != nullptr);
        holdToQuit.cancel();
        QTRY_VERIFY(visibleHint() == nullptr);
        QTest::qWait(1200);
        QCOMPARE(quitRequested.count(), 0);
    }

    // Held the full second: quits once, hint gone.
    void heldLongEnoughQuitsOnce()
    {
        Ui::HoldToQuit holdToQuit;
        QSignalSpy quitRequested(&holdToQuit, &Ui::HoldToQuit::quitRequested);
        showAnchor();

        holdToQuit.pressed();
        QTRY_VERIFY(visibleHint() != nullptr);
        QTRY_COMPARE(quitRequested.count(), 1); // the ~1 s hold
        QTRY_VERIFY(visibleHint() == nullptr);
    }

    // Auto-repeats slipping through (the key monitor filters most, not
    // all): the clock must not restart per repeat — it would stretch the
    // hold forever.
    void repeatsDoNotRestartTheHold()
    {
        Ui::HoldToQuit holdToQuit;
        QSignalSpy quitRequested(&holdToQuit, &Ui::HoldToQuit::quitRequested);
        showAnchor();

        holdToQuit.pressed();
        QTest::qWait(600); // well over halfway, key still down
        holdToQuit.pressed(); // the repeat
        // Not restarted: the quit comes at the original deadline (1 s),
        // not a new one from the repeat (600 ms + 1 s) — 1300 ms total
        // sits past the former, short of the latter.
        QTest::qWait(700);
        QCOMPARE(quitRequested.count(), 1);
        QTRY_VERIFY(visibleHint() == nullptr);
    }
};

QObject* makeHoldToQuitTest() { return new HoldToQuitTest; }

} // namespace Tests

#include "HoldToQuitTest.moc"
