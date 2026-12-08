#include <QApplication>
#include <QClipboard>
#include <QGuiApplication>
#include <QJsonObject>
#include <QTest>
#include <QThreadPool>
#include <QVBoxLayout>
#include <QWheelEvent>

#include "AuthCard.h"
#include "CopyButton.h"
#include "PictureOverlay.h"
#include "QrCodeView.h"

namespace Tests {

// The sign-in card: its code's copy button, its QR code, and the whole of the
// window that takes on a click.
class QrCodeViewTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        window_ = std::make_unique<QWidget>();
        auto* layout = new QVBoxLayout(window_.get());
        card_ = new Ui::AuthCard(window_.get());
        layout->addWidget(card_);
        layout->addStretch(1);
        window_->resize(700, 600);
        window_->show();
        card_->showState(prompt());
        QVERIFY(QTest::qWaitForWindowExposed(window_.get()));
    }

    void cleanup() { window_.reset(); }

    // A photo over the window goes larger by the wheel, smoothly.
    void theWheelZoomsAPhotoSmoothly()
    {
        auto* photo = new Ui::PictureOverlay(window_.get(), nullptr);
        photo->setPhoto(true);
        QPixmap picture(400, 200);
        picture.fill(Qt::red);
        photo->present(QRect(10, 10, 56, 56), picture);
        const auto turn = [photo](int notches) {
            const QPointF at(200, 300);
            QWheelEvent event(at, photo->mapToGlobal(at), { }, QPoint(0, 120 * notches), Qt::NoButton, Qt::NoModifier,
                Qt::NoScrollPhase, false);
            QApplication::sendEvent(photo, &event);
        };
        // Two notches before it has moved: both count.
        turn(1);
        turn(1);
        QCOMPARE(photo->zoom(), 1.0);
        QTRY_VERIFY(photo->zoom() > 1.0 && photo->zoom() < 1.5);
        QTRY_COMPARE(photo->zoom(), 1.5625);
        turn(-10);
        QTRY_COMPARE(photo->zoom(), 1.0);
    }

    void aDeviceCodeComesWithItsAddressAsAQrCode()
    {
        QVERIFY(view()->isVisible());
        QCOMPARE(view()->content(), QStringLiteral("https://ya.ru/device"));
        shot("card");
        card_->showState({ true, { }, QStringLiteral("expired") });
        QVERIFY(!view()->isVisible());
    }

    void theCodeIsCopiedFromBesideIt()
    {
        auto* copy = card_->findChild<Ui::CopyButton*>();
        QVERIFY(copy != nullptr && copy->isVisible());
        QTest::mouseClick(copy, Qt::LeftButton);
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("abc123"));
        QVERIFY(copy->isCopied());
        QTRY_VERIFY(!copy->isCopied());
    }

    void aClickTakesItOverTheWindowAndEscapeBack()
    {
        QTest::mouseClick(view(), Qt::LeftButton);
        QVERIFY(view()->isExpanded());
        auto* full = overlay();
        QVERIFY(full != nullptr);
        QCOMPARE(full->geometry(), window_->rect());
        QCOMPARE(window_->focusWidget(), full);
        QTest::qWait(500);
        shot("expanded");
        // It follows the window.
        window_->resize(500, 700);
        QTRY_COMPARE(full->size(), window_->size());
        QTest::keyClick(full, Qt::Key_Escape);
        QVERIFY(!view()->isExpanded());
        QTRY_VERIFY(overlay() == nullptr);
        QCOMPARE(window_->focusWidget(), view());
    }

    void aClickOnItTakesItBack()
    {
        QTest::mouseClick(view(), Qt::LeftButton);
        QTest::mouseClick(overlay(), Qt::LeftButton);
        QVERIFY(!view()->isExpanded());
        QTRY_VERIFY(overlay() == nullptr);
    }

    // The same prompt again (the page refreshing itself) leaves it be.
    void theSamePromptAgainKeepsItExpanded()
    {
        QTest::mouseClick(view(), Qt::LeftButton);
        card_->showState(prompt());
        QTest::qWait(100);
        QVERIFY(view()->isExpanded());
    }

    void signingInTakesItAway()
    {
        QTest::mouseClick(view(), Qt::LeftButton);
        card_->hide();
        QTRY_VERIFY(overlay() == nullptr);
    }

    void goingWithItsCardLeavesNothingOver()
    {
        QTest::mouseClick(view(), Qt::LeftButton);
        delete card_;
        QVERIFY(overlay() == nullptr);
        // The picture it asked for arrives to nobody.
        QVERIFY(QThreadPool::globalInstance()->waitForDone());
        QCoreApplication::processEvents();
    }

private:
    static Rpc::AuthStates::State prompt()
    {
        AuthMethod code;
        code.kind = QStringLiteral("code");
        code.url = QStringLiteral("https://ya.ru/device");
        code.code = QStringLiteral("abc123");
        return { true, { code }, { } };
    }

    Ui::QrCodeView* view() const { return card_->findChild<Ui::QrCodeView*>(); }

    QWidget* overlay() const { return window_->findChild<QWidget*>(QStringLiteral("pictureOverlay")); }

    // For looking at it: CLOUDMUS_QR_SHOTS=<directory>.
    void shot(const char* name) const
    {
        if (const QString dir = qEnvironmentVariable("CLOUDMUS_QR_SHOTS"); !dir.isEmpty())
            window_->grab().save(dir + QStringLiteral("/desktop-qr-") + QLatin1String(name) + QStringLiteral(".png"));
    }

    std::unique_ptr<QWidget> window_;
    Ui::AuthCard* card_ = nullptr;
};

QObject* makeQrCodeViewTest() { return new QrCodeViewTest; }

} // namespace Tests

#include "QrCodeViewTest.moc"
