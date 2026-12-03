#include <QQmlError>
#include <QTest>

#include "QmlErrors.h"

namespace Tests {

namespace {
QQmlError error(const QString& description, const QString& url = QStringLiteral("qrc:/qt/qml/Cloudmus/Mobile/qml/Main.qml"))
{
    QQmlError result;
    result.setUrl(QUrl(url));
    result.setLine(12);
    result.setDescription(description);
    return result;
}
}

class QmlErrorsTest : public QObject {
    Q_OBJECT
private slots:
    void reportsBugsInOurQml_data()
    {
        QTest::addColumn<QString>("message");
        QTest::newRow("TypeError") << QStringLiteral("TypeError: Cannot read property 'name' of undefined");
        QTest::newRow("ReferenceError") << QStringLiteral("ReferenceError: nope is not defined");
        QTest::newRow("not a function")
            << QStringLiteral("TypeError: Property 'refresh' of object QObject is not a function");
        QTest::newRow("binding loop") << QStringLiteral("Binding loop detected for property \"width\"");
        QTest::newRow("non-existent property") << QStringLiteral("Cannot assign to non-existent property \"foo\"");
        QTest::newRow("wrong type") << QStringLiteral("Unable to assign QString to int");
        QTest::newRow("unknown type") << QStringLiteral("Foo is not a type");
    }

    void reportsBugsInOurQml()
    {
        QFETCH(QString, message);
        QVERIFY(Ui::isReportableQmlError(error(message)));
    }

    void ignoresWhatTheAppLivesWith_data()
    {
        QTest::addColumn<QString>("message");
        QTest::newRow("image missing") << QStringLiteral("QML Image: Cannot open: file:///nope.png");
        QTest::newRow("animated image") << QStringLiteral("QML AnimatedImage: Error Reading Animated Image File");
        QTest::newRow("transfer") << QStringLiteral("QML Image: Error transferring https://x/y.jpg - server replied: Not Found");
        QTest::newRow("no host") << QStringLiteral("QML Image: Host cover.example not found");
        QTest::newRow("timeout") << QStringLiteral("QML Image: Network timed out");
        QTest::newRow("a replica not there yet") << QStringLiteral("Unable to assign [undefined] to QString");
        QTest::newRow("null") << QStringLiteral("Unable to assign [null] to int");
        QTest::newRow("no network in an error") << QStringLiteral("TypeError: network request failed");
    }

    void ignoresWhatTheAppLivesWith()
    {
        QFETCH(QString, message);
        QVERIFY(!Ui::isReportableQmlError(error(message)));
    }

    void ignoresQtsOwnFiles()
    {
        QVERIFY(!Ui::isReportableQmlError(
            error(QStringLiteral("TypeError: x"), QStringLiteral("qrc:/qt-project.org/imports/QtQuick/Controls/Basic/Button.qml"))));
        QVERIFY(!Ui::isReportableQmlError(error(QStringLiteral("TypeError: x"), QStringLiteral("file:///tmp/x.qml"))));
    }
};

} // namespace Tests

QTEST_GUILESS_MAIN(Tests::QmlErrorsTest)
#include "QmlErrorsTest.moc"
