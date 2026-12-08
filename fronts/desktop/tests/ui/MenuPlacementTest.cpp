#include <QMenu>
#include <QStyleFactory>
#include <QTest>
#include <QToolButton>

#include "Spacing.h"
#include "Style.h"

namespace Tests {

// A button's menu: its visible panel, without the shadow around it, is lined
// up with the button and the same gap away, wherever in the window that is.
class MenuPlacementTest : public QObject {
    Q_OBJECT

private slots:
    void aMenuIsLinedUpWithItsButton_data()
    {
        QTest::addColumn<QPoint>("at");
        QTest::addColumn<bool>("leftAligned");
        QTest::addColumn<bool>("below");
        QTest::addColumn<bool>("own");
        for (const bool own : { false, true }) {
            const char* kind = own ? "own" : "popped up";
            QTest::addRow("top left, %s", kind) << QPoint(20, 20) << true << true << own;
            QTest::addRow("top right, %s", kind) << QPoint(440, 20) << false << true << own;
            QTest::addRow("bottom left, %s", kind) << QPoint(20, 340) << true << false << own;
            QTest::addRow("bottom right, %s", kind) << QPoint(440, 340) << false << false << own;
        }
    }

    void aMenuIsLinedUpWithItsButton()
    {
        QFETCH(QPoint, at);
        QFETCH(bool, leftAligned);
        QFETCH(bool, below);
        QFETCH(bool, own);

        Theme::CloudMusStyle style(QStyleFactory::create(QStringLiteral("Fusion")));
        QWidget window;
        window.setGeometry(120, 120, 500, 400);
        auto* button = new QToolButton(&window);
        button->setGeometry(QRect(at, QSize(36, 36)));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        auto* menu = new QMenu(button);
        menu->setStyle(&style);
        menu->addAction(QStringLiteral("Refresh"));
        menu->addAction(QStringLiteral("Settings of the source"));
        if (own) {
            button->setPopupMode(QToolButton::InstantPopup);
            button->setMenu(menu);
            // As a press does, which waits for the menu to close.
            menu->popup(button->mapToGlobal(QPoint(0, button->height())));
        } else {
            Theme::popupMenu(menu, button);
        }
        QTRY_VERIFY(menu->isVisible());
        const int margin = style.pixelMetric(QStyle::PM_MenuPanelWidth, nullptr, menu);
        const QRect panel = menu->geometry().adjusted(margin, margin, -margin, -margin);
        const QRect buttonAt(button->mapToGlobal(QPoint(0, 0)), button->size());
        if (leftAligned)
            QCOMPARE(panel.left(), buttonAt.left());
        else
            QCOMPARE(panel.right(), buttonAt.right());
        if (below)
            QCOMPARE(panel.top(), buttonAt.bottom() + 1 + Theme::Spacing::space1);
        else
            QCOMPARE(panel.bottom(), buttonAt.top() - 1 - Theme::Spacing::space1);
        delete menu;
    }
};

QObject* makeMenuPlacementTest() { return new MenuPlacementTest; }

} // namespace Tests

#include "MenuPlacementTest.moc"
