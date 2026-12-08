#include <QCoreApplication>
#include <QLocale>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>

#include "FakeBackend.h"
#include "Languages.h"
#include "RpcClient.h"
#include "RpcMethods.h"
#include "TestSupport.h"
#include "Translator.h"

namespace Tests {

namespace {
Rpc::BackendManifest fakeManifest()
{
    Rpc::BackendManifest manifest;
    manifest.id = QStringLiteral("fake");
    manifest.name = QStringLiteral("Fake Source");
    manifest.argv = fakeBackendArgv();
    return manifest;
}
} // namespace

class I18nTest : public QObject {
    Q_OBJECT

private slots:
    void cleanup() { QLocale::setDefault(QLocale::c()); }

    void aChosenLanguageWins()
    {
        QCOMPARE(I18n::resolveLanguage(QStringLiteral("fr"), { QStringLiteral("ru-RU") }), QStringLiteral("fr"));
    }

    void autoTakesTheFirstSystemLanguageWeHave()
    {
        const QStringList system { QStringLiteral("ja-JP"), QStringLiteral("be_BY"), QStringLiteral("ru-RU") };
        QCOMPARE(I18n::resolveLanguage(QString(), system), QStringLiteral("be"));
        QCOMPARE(I18n::resolveLanguage(QString(), { QStringLiteral("de-Latn-AT") }), QStringLiteral("de"));
    }

    void anUnknownLanguageFallsBackToEnglish()
    {
        QCOMPARE(I18n::resolveLanguage(QString(), { QStringLiteral("ja-JP") }), QStringLiteral("en"));
        QCOMPARE(I18n::resolveLanguage(QStringLiteral("xx"), { }), QStringLiteral("en"));
    }

    void everyLanguageTheFrontClaimsIsListed()
    {
        QStringList codes;
        for (const I18n::Language& language : I18n::supportedLanguages())
            codes << language.code;
        codes.sort();
        QCOMPARE(codes,
            (QStringList { QStringLiteral("be"), QStringLiteral("de"), QStringLiteral("en"), QStringLiteral("es"),
                QStringLiteral("fr"), QStringLiteral("it"), QStringLiteral("pt"), QStringLiteral("ru") }));
    }

    void theTranslatorSetsTheLocaleAndAnnouncesTheChange()
    {
        I18n::Translator translator(QStringLiteral(":/no-such-catalogs"));
        QSignalSpy spy(&translator, &I18n::Translator::languageChanged);
        translator.setLanguage(QStringLiteral("de"));
        QCOMPARE(translator.language(), QStringLiteral("de"));
        QCOMPARE(QLocale().language(), QLocale::German);
        QCOMPARE(spy.count(), 1);
        translator.setLanguage(QStringLiteral("de"));
        QCOMPARE(spy.count(), 1); // already in effect
        translator.setLanguage(QStringLiteral("en"));
        QCOMPARE(spy.count(), 2);
    }

    void aTextIsTranslatedWhereverItIsShown()
    {
        I18n::Translator translator;
        translator.setLanguage(QStringLiteral("ru"));
        const auto undo = qScopeGuard([&translator]() { translator.setLanguage(QStringLiteral("en")); });
        for (const char* context : { "Ui::AuthCard", "SignInCard", "NoSuchPlace" })
            QCOMPARE(QCoreApplication::translate(context, "Manually"), QStringLiteral("Вручную"));
        // One English word, two in Russian: the code tells them apart.
        QCOMPARE(QCoreApplication::translate("X", "Next"), QStringLiteral("Следующий"));
        QCOMPARE(QCoreApplication::translate("X", "Next", "introduction"), QStringLiteral("Далее"));
        QCOMPARE(QCoreApplication::translate("X", "Deleted %n track(s)", nullptr, 5), QStringLiteral("Удалено 5 треков"));
        QCOMPARE(QCoreApplication::translate("X", "Never heard of"), QStringLiteral("Never heard of"));
    }

    void everyLanguageHasItsCatalog()
    {
        I18n::Translator translator;
        for (const I18n::Language& language : I18n::supportedLanguages()) {
            if (language.code == QLatin1String("en"))
                continue;
            translator.setLanguage(language.code);
            QVERIFY2(QCoreApplication::translate("X", "Sign out") != QLatin1String("Sign out"),
                qPrintable(language.code));
        }
        translator.setLanguage(QStringLiteral("en"));
    }

    void aBackendIsToldTheLanguageAtStartAndLater()
    {
        Rpc::RpcClient client(fakeManifest());
        await(client.start(QProcessEnvironment::systemEnvironment(), QStringLiteral("ru")));
        QCOMPARE(client.sourceDescription(), QStringLiteral("locale=ru"));

        await(client.setLanguage(QStringLiteral("de")));
        QCOMPARE(client.sourceDescription(), QStringLiteral("locale=de"));
        const QJsonObject current = await(client.callRaw(QStringLiteral("fake.currentLocale"), { }, 5000));
        QCOMPARE(current.value(QStringLiteral("locale")).toString(), QStringLiteral("de"));
        await(client.shutdown());
    }

    void noLocaleMeansTheBackendsDefault()
    {
        Rpc::RpcClient client(fakeManifest());
        await(client.start(QProcessEnvironment::systemEnvironment()));
        QCOMPARE(client.sourceDescription(), QStringLiteral("locale=en"));
        await(client.shutdown());
    }
};

QObject* makeI18nTest() { return new I18nTest; }

} // namespace Tests

#include "I18nTest.moc"
