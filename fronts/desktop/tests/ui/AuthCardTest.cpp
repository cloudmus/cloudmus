#include <QApplication>
#include <QJsonObject>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>
#include <QToolButton>
#include <QVBoxLayout>

#include "AuthCard.h"
#include "CapabilityTags.h"
#include "CoverArtCache.h"
#include "PlaylistSheet.h"
#include "SourcePanel.h"
#include "StyleSheet.h"

namespace Tests {

// The sign-in card's ways in, and the source's page around it.
class AuthCardTest : public QObject {
    Q_OBJECT

    using Offer = SignIn::BrowserSignIn::Offer;

private slots:
    // For the pictures only: the style sheet is the whole app's.
    void initTestCase()
    {
        if (qEnvironmentVariableIsSet("CLOUDMUS_AUTH_SHOTS"))
            Theme::applyGlobalStyleSheet(*qApp);
    }

    void init()
    {
        window_ = std::make_unique<QWidget>();
        card_ = new Ui::AuthCard(window_.get());
        card_->setSource(QStringLiteral("one"), QStringLiteral("One"));
        auto* layout = new QVBoxLayout(window_.get());
        layout->addWidget(card_);
        layout->addStretch(1);
        window_->resize(640, 420);
        window_->show();
        QVERIFY(QTest::qWaitForWindowExposed(window_.get()));
    }

    void cleanup() { window_.reset(); }

    void theBrowserFirstWithTheFormToChoose()
    {
        QSignalSpy requested(card_, &Ui::AuthCard::browserRequested);
        card_->showState(prompt(), available());
        QVERIFY(way("browser")->isVisible() && way("browser")->isChecked());
        QVERIFY(way("browser")->text().startsWith(QStringLiteral("★")));
        QVERIFY(!way("form")->isChecked());
        shot("browser");
        QTest::mouseClick(action(), Qt::LeftButton);
        QCOMPARE(requested.count(), 1);

        QTest::mouseClick(way("form"), Qt::LeftButton);
        QVERIFY(form()->isVisible() && way("form")->isChecked() && !way("browser")->isChecked());
        shot("manual");
        // The one chosen already stays so.
        QTest::mouseClick(way("form"), Qt::LeftButton);
        QVERIFY(way("form")->isChecked());
    }

    void whatIsTypedOutlivesTheCardsRefreshes()
    {
        card_->showState(prompt(), available());
        QTest::mouseClick(way("form"), Qt::LeftButton);
        form()->setPlainText(QStringLiteral("cookie: x"));
        card_->showState(prompt(), available());
        card_->setBusy(true);
        QVERIFY(!action()->isEnabled());
        card_->setBusy(false);
        QTest::mouseClick(way("browser"), Qt::LeftButton);
        QTest::mouseClick(way("form"), Qt::LeftButton);
        QCOMPARE(form()->toPlainText(), QStringLiteral("cookie: x"));
        QSignalSpy submitted(card_, &Ui::AuthCard::submitRequested);
        QTest::mouseClick(action(), Qt::LeftButton);
        QCOMPARE(submitted.value(0).value(0).toJsonObject().value(QStringLiteral("headers")).toString(),
            QStringLiteral("cookie: x"));

        // Not another source's.
        card_->setSource(QStringLiteral("two"), QStringLiteral("Two"));
        card_->showState(prompt(), available());
        QVERIFY(way("browser")->isChecked());
        QTest::mouseClick(way("form"), Qt::LeftButton);
        QCOMPARE(form()->toPlainText(), QString());
    }

    void whileTheWindowIsOpenItCanBeBroughtBack()
    {
        Offer offer = available();
        offer.open = true;
        card_->showState(prompt(), offer);
        QVERIFY(action()->isVisible() && action()->isEnabled());
        QCOMPARE(action()->text(), QStringLiteral("Show the window"));
        shot("open");
    }

    void oneWayIsNoChoice()
    {
        card_->showState(prompt());
        QVERIFY(form()->isVisible());
        QVERIFY(way("form") == nullptr || !way("form")->isVisible());
    }

    void aBrowserToInstallComesAfterWhatWorks()
    {
        Offer offer;
        offer.installable = true;
        offer.installCommand = QStringLiteral("sudo apt install libwebkit2gtk-4.1-0");
        card_->showState(prompt(), offer);
        QVERIFY(way("form")->isChecked() && form()->isVisible());
        QTest::mouseClick(way("browser"), Qt::LeftButton);
        QVERIFY(shows(offer.installCommand));
        QVERIFY(!action()->isVisible());
        shot("install");
        // Installed since: it's on.
        card_->showState(prompt(), available());
        QVERIFY(!shows(offer.installCommand));
        QVERIFY(way("browser")->isChecked() && action()->isVisible());
    }

    // As the source lists them.
    void theSourcesOwnOrderStands()
    {
        Rpc::AuthStates::State state = prompt();
        AuthMethod code;
        code.kind = QStringLiteral("code");
        code.url = QStringLiteral("https://ya.ru/device");
        code.code = QStringLiteral("abc123");
        state.methods.prepend(code);
        card_->showState(state, available());
        QVERIFY(way("code")->isChecked());
        QVERIFY(!action()->isVisible());
    }

    void withNoWayItCanBeAskedAgain()
    {
        QSignalSpy retried(card_, &Ui::AuthCard::retryRequested);
        card_->showState({ true, {}, QStringLiteral("It went wrong") });
        QVERIFY(shows(QStringLiteral("It went wrong")));
        shot("error");
        QTest::mouseClick(action(), Qt::LeftButton);
        QCOMPARE(retried.count(), 1);
        card_->showState({ true, {}, {} });
        card_->setBusy(true);
        QVERIFY(!action()->isVisible());
        QVERIFY(!shows(QStringLiteral("It went wrong")));
    }

    void aSourcesPageIsTheSignInOrThePlaylists()
    {
        Covers::CoverArtCache covers;
        QWidget window;
        window.resize(760, 560);
        Ui::PlaylistSheet sheet(&covers, &window);
        sheet.resize(window.size());
        sheet.showSource(QStringLiteral("YouTube Music"), QStringLiteral("Playlists and radio"), QString(), QString());
        window.show();
        sheet.show();
        auto* menu = sheet.findChild<QToolButton*>(QStringLiteral("sourceMenuButton"));
        QVERIFY(menu->isVisible());
        QSignalSpy menuRequested(&sheet, &Ui::PlaylistSheet::sourceMenuRequested);
        QTest::mouseClick(menu, Qt::LeftButton);
        QCOMPARE(menuRequested.count(), 1);
        Ui::SourcePanel& panel = *sheet.sourcePanel();
        panel.setSource(QStringLiteral("one"), QStringLiteral("One"),
            { { QStringLiteral("browse"),
                QJsonObject { { QStringLiteral("playlists"), true }, { QStringLiteral("radio"), true },
                    { QStringLiteral("likedTracks"), true }, { QStringLiteral("search"), true } } } });
        Playlist playlist;
        playlist.id = QStringLiteral("p");
        playlist.title = QStringLiteral("Morning");
        panel.setPlaylists({ }, { playlist }, false);
        panel.showSignIn(prompt(), available());
        auto* card = panel.findChild<Ui::AuthCard*>();
        auto* tags = panel.findChild<Ui::CapabilityTags*>();
        QVERIFY(card->isVisible() && tags->isVisible());
        QVERIFY(card->mapTo(&panel, QPoint()).y() < tags->mapTo(&panel, QPoint()).y());
        save(window, "page-sign-in");
        panel.hideSignIn();
        QVERIFY(!card->isVisible() && !tags->isVisible());
        save(window, "page-playlists");
        // A playlist's page has none.
        sheet.showTracks(QStringLiteral("Morning"), QString(), QString(), QStringLiteral("m"), QString(), true);
        QVERIFY(!menu->isVisible());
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
        form.message = QStringLiteral("Paste the <b>request headers</b> below.");
        AuthField field;
        field.name = QStringLiteral("headers");
        field.secret = false;
        field.multiline = true;
        form.fields = QList<AuthField> { field };
        return { true, { browser, form }, {} };
    }

    QPushButton* way(const char* kind) const
    {
        return card_->findChild<QPushButton*>(QStringLiteral("authWay_") + QLatin1String(kind));
    }
    QPushButton* action() const { return card_->findChild<QPushButton*>(QStringLiteral("signInAction")); }
    QPlainTextEdit* form() const { return card_->findChild<QPlainTextEdit*>(); }

    bool shows(const QString& text) const
    {
        for (const QLabel* label : card_->findChildren<QLabel*>()) {
            if (label->isVisible() && label->text() == text)
                return true;
        }
        return false;
    }

    // For looking at it: CLOUDMUS_AUTH_SHOTS=<directory>.
    void shot(const char* name) const { save(*window_, name); }
    static void save(QWidget& widget, const char* name)
    {
        if (const QString dir = qEnvironmentVariable("CLOUDMUS_AUTH_SHOTS"); !dir.isEmpty()) {
            QTest::qWait(50);
            widget.grab().save(dir + QStringLiteral("/auth-") + QLatin1String(name) + QStringLiteral(".png"));
        }
    }

    std::unique_ptr<QWidget> window_;
    Ui::AuthCard* card_ = nullptr;
};

QObject* makeAuthCardTest() { return new AuthCardTest; }

} // namespace Tests

#include "AuthCardTest.moc"
