#include <QApplication>
#include <QClipboard>
#include <QGuiApplication>
#include <QJsonObject>
#include <QPointer>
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
    void init() { makeWindow(false); }

    void cleanup() { window_.reset(); }

    // Opening, it first shows the window as it was, glass included.
    void itOpensOnAPictureOfTheWindow_data()
    {
        QTest::addColumn<bool>("glass");
        QTest::newRow("opaque") << false;
        QTest::newRow("glass") << true;
    }

    void itOpensOnAPictureOfTheWindow()
    {
        QFETCH(bool, glass);
        makeWindow(glass);
        const QImage before = window_->grab().toImage().convertToFormat(QImage::Format_ARGB32);
        auto* photo = new Ui::PictureOverlay(window_.get(), nullptr);
        photo->setPhoto(true);
        QPixmap picture(400, 200);
        picture.fill(Qt::red);
        photo->present(QRect(10, 10, 56, 56), picture);
        QCOMPARE(window_->grab().toImage().convertToFormat(QImage::Format_ARGB32), before);
    }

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

    // The caption's lines are links: a click on one asks for what it names and
    // leaves the picture be; a click anywhere else closes it.
    void aCaptionLineIsClickedWithoutClosing()
    {
        auto* photo = new Ui::PictureOverlay(window_.get(), nullptr);
        photo->setPhoto(true);
        Covers::ImageCaption caption;
        caption.kind = Covers::ImageCaption::Kind::Artist;
        caption.title = QStringLiteral("Someone");
        photo->setCaption(caption);
        QPixmap picture(400, 200);
        picture.fill(Qt::red);
        photo->present(QRect(10, 10, 56, 56), picture);
        QTRY_VERIFY(photo->isOpen());
        QList<Covers::ImageCaption::Target> asked;
        int closed = 0;
        photo->onCaptionClicked = [&asked](Covers::ImageCaption::Target target) { asked.append(target); };
        photo->onCloseRequested = [&closed]() { ++closed; };
        // Where the plate is, bottom left: inside its padding.
        const QPoint onLine(40, photo->height() - 40);
        QTest::mouseClick(photo, Qt::LeftButton, Qt::NoModifier, onLine);
        QCOMPARE(asked, QList<Covers::ImageCaption::Target>({ Covers::ImageCaption::Target::Artist }));
        QCOMPARE(closed, 0);
        QTest::mouseClick(photo, Qt::LeftButton, Qt::NoModifier, QPoint(photo->width() / 2, 20));
        QCOMPARE(closed, 1);
        QCOMPARE(asked.size(), 1);
    }

    // Neither its way over the window nor zooming repaint the window under
    // it: it shows a picture of it. Once it's gone, the window is there again.
    void itLeavesTheWindowUnderItUnpainted()
    {
        auto* photo = new Ui::PictureOverlay(window_.get(), nullptr);
        photo->setPhoto(true);
        QPixmap picture(400, 200);
        picture.fill(Qt::red);
        photo->present(QRect(10, 10, 56, 56), picture);
        PaintCounter under;
        card_->installEventFilter(&under);
        QTest::qWait(500);
        const QPointF at(200, 300);
        QWheelEvent wheel(
            at, photo->mapToGlobal(at), { }, QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(photo, &wheel);
        QTRY_COMPARE(photo->zoom(), 1.25);
        QCoreApplication::processEvents();
        QCOMPARE(under.count, 0);
        QPointer<Ui::PictureOverlay> gone(photo);
        photo->dismiss();
        const int grabbed = under.count;
        QTRY_VERIFY(gone == nullptr);
        QTRY_VERIFY(under.count > grabbed);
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
    void makeWindow(bool glass)
    {
        window_ = std::make_unique<QWidget>();
        // Before the native window exists, as on MainWindow.
        window_->setAttribute(Qt::WA_TranslucentBackground, glass);
        auto* layout = new QVBoxLayout(window_.get());
        card_ = new Ui::AuthCard(window_.get());
        layout->addWidget(card_);
        layout->addStretch(1);
        window_->resize(700, 600);
        window_->show();
        card_->showState(prompt());
        QVERIFY(QTest::qWaitForWindowExposed(window_.get()));
    }

    struct PaintCounter : QObject {
        int count = 0;
        bool eventFilter(QObject*, QEvent* event) override
        {
            if (event->type() == QEvent::Paint)
                ++count;
            return false;
        }
    };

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
