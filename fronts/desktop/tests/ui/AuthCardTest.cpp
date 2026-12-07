#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>
#include <QVBoxLayout>

#include "AuthCard.h"

namespace Tests {

// The sign-in card's ways in: a browser window, and the form beside it.
class AuthCardTest : public QObject {
    Q_OBJECT

    using Offer = SignIn::BrowserSignIn::Offer;

private slots:
    void init()
    {
        window_ = std::make_unique<QWidget>();
        card_ = new Ui::AuthCard(Ui::AuthCard::Look::Standalone, window_.get());
        (new QVBoxLayout(window_.get()))->addWidget(card_);
        window_->resize(700, 400);
        window_->show();
        QVERIFY(QTest::qWaitForWindowExposed(window_.get()));
    }

    void cleanup() { window_.reset(); }

    void theBrowserFirstWithTheFormAtHand()
    {
        QSignalSpy requested(card_, &Ui::AuthCard::browserRequested);
        card_->showPrompt(prompt(), available());
        QVERIFY(signIn()->isVisible());
        QVERIFY(form() == nullptr);
        shot("browser");
        QTest::mouseClick(signIn(), Qt::LeftButton);
        QCOMPARE(requested.count(), 1);

        QTest::mouseClick(other(), Qt::LeftButton);
        QVERIFY(form() != nullptr);
        QVERIFY(!signIn()->isVisible());
        shot("manual");
        // The page refreshing itself keeps the choice, another source doesn't.
        card_->showPrompt(prompt(), available());
        QVERIFY(form() != nullptr);
        QTest::mouseClick(other(), Qt::LeftButton);
        QVERIFY(signIn()->isVisible());
        QTest::mouseClick(other(), Qt::LeftButton);
        card_->forgetManual();
        card_->showPrompt(prompt(), available());
        QVERIFY(signIn()->isVisible());
    }

    void whileTheWindowIsOpenItCanBeBroughtBack()
    {
        Offer offer = available();
        offer.open = true;
        card_->showPrompt(prompt(), offer);
        QVERIFY(signIn()->isVisible() && signIn()->isEnabled());
        QCOMPARE(signIn()->text(), QStringLiteral("Show the window"));
        shot("open");
        card_->showError(QStringLiteral("no"));
        QVERIFY(!signIn()->isVisible() && !other()->isVisible());
    }

    void noBrowserIsTheFormAlone()
    {
        card_->showPrompt(prompt());
        QVERIFY(form() != nullptr);
        QVERIFY(!signIn()->isVisible() && !other()->isVisible());
    }

    void aBrowserToInstallIsNamedUnderTheForm()
    {
        Offer offer;
        offer.installable = true;
        offer.installCommand = QStringLiteral("sudo apt install libwebkit2gtk-4.1-0");
        card_->showPrompt(prompt(), offer);
        QVERIFY(form() != nullptr);
        const auto shown = [this](const QString& text) {
            for (const QLabel* label : card_->findChildren<QLabel*>()) {
                if (label->isVisible() && label->text() == text)
                    return true;
            }
            return false;
        };
        QVERIFY(shown(offer.installCommand));
        shot("install");
        card_->showPrompt(prompt(), available());
        QVERIFY(!shown(offer.installCommand));
    }

    // A source with a code of its own preferred keeps it.
    void theSourcesOwnPreferenceStands()
    {
        Rpc::AuthStates::State state = prompt();
        AuthMethod code;
        code.kind = QStringLiteral("code");
        code.url = QStringLiteral("https://ya.ru/device");
        code.code = QStringLiteral("abc123");
        state.methods.prepend(code);
        card_->showPrompt(state, available());
        QVERIFY(!signIn()->isVisible() && !other()->isVisible());
    }

private:
    static Offer available()
    {
        Offer offer;
        offer.available = true;
        return offer;
    }

    static Rpc::AuthStates::State prompt()
    {
        AuthMethod browser;
        browser.kind = QStringLiteral("browser");
        browser.url = QStringLiteral("https://accounts.example.com/");
        browser.cookieUrls = QStringList { QStringLiteral("https://music.example.com") };
        browser.doneCookies = QStringList { QStringLiteral("sid") };
        AuthMethod form;
        form.kind = QStringLiteral("form");
        AuthField field;
        field.name = QStringLiteral("headers");
        field.multiline = true;
        form.fields = QList<AuthField> { field };
        return { true, { browser, form }, {} };
    }

    QPushButton* signIn() const { return card_->findChild<QPushButton*>(QStringLiteral("browserSignIn")); }
    QPushButton* other() const { return card_->findChild<QPushButton*>(QStringLiteral("switchSignIn")); }
    QPlainTextEdit* form() const { return card_->findChild<QPlainTextEdit*>(); }

    // For looking at it: CLOUDMUS_AUTH_SHOTS=<directory>.
    void shot(const char* name) const
    {
        if (const QString dir = qEnvironmentVariable("CLOUDMUS_AUTH_SHOTS"); !dir.isEmpty()) {
            QTest::qWait(50);
            window_->grab().save(dir + QStringLiteral("/auth-") + QLatin1String(name) + QStringLiteral(".png"));
        }
    }

    std::unique_ptr<QWidget> window_;
    Ui::AuthCard* card_ = nullptr;
};

QObject* makeAuthCardTest() { return new AuthCardTest; }

} // namespace Tests

#include "AuthCardTest.moc"
