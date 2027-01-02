#include "TestRunner.h"

#include <QCoreApplication>
#include <QDir>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

#include <cstdio>
#include <memory>

namespace Tests {

namespace {

// Every test function of the class, or each of its data rows as "function:row".
// QtTest tells the rows only by printing them: asked of this same binary.
QStringList testCases(const QString& name)
{
    QProcess lister;
    lister.start(QCoreApplication::applicationFilePath(),
        { QStringLiteral("--only"), name, QStringLiteral("-datatags") });
    if (!lister.waitForFinished() || lister.exitStatus() != QProcess::NormalExit || lister.exitCode() != 0)
        qFatal("Can't list the tests of %s", qPrintable(name));
    QStringList cases;
    const auto lines = QString::fromLocal8Bit(lister.readAllStandardOutput()).split(QLatin1Char('\n'));
    for (const QString& line : lines) {
        // "Class function" or "Class function row", the row with any spaces.
        const QString function = line.section(QLatin1Char(' '), 1, 1).trimmed();
        const QString row = line.section(QLatin1Char(' '), 2).trimmed();
        if (!function.isEmpty())
            cases.append(row.isEmpty() ? function : function + QLatin1Char(':') + row);
    }
    if (cases.isEmpty())
        qFatal("%s listed no tests", qPrintable(name));
    return cases;
}

} // namespace

void useThrowawayHome()
{
#ifdef Q_OS_UNIX
    // A short name: the paths of local sockets in there have some 100 bytes.
    static const QTemporaryDir home(QDir::tempPath() + QStringLiteral("/cm-XXXXXX"));
    if (!home.isValid())
        qFatal("No throwaway home: %s", qPrintable(home.errorString()));
    const QString scratch = home.filePath(QStringLiteral("t"));
    QDir().mkpath(scratch);
    qputenv("HOME", home.path().toLocal8Bit());
    qputenv("TMPDIR", scratch.toLocal8Bit());
#endif
}

int runTests(std::initializer_list<QObject* (*)()> tests, int argc, char** argv)
{
    QStringList arguments;
    QString only;
    int part = 1;
    int parts = 1;
    for (int i = 0; i < argc; ++i) {
        const QString argument = QString::fromLocal8Bit(argv[i]);
        if (argument == QLatin1String("--only") && i + 1 < argc) {
            only = QString::fromLocal8Bit(argv[++i]);
        } else if (argument == QLatin1String("--part") && i + 1 < argc) {
            const QStringList numbers = QString::fromLocal8Bit(argv[++i]).split(QLatin1Char('/'));
            part = numbers.value(0).toInt();
            parts = numbers.value(1).toInt();
            if (part < 1 || part > parts) {
                std::fprintf(stderr, "--part takes i/n, i from 1 to n\n");
                return 2;
            }
        } else {
            arguments.append(argument);
        }
    }

    int failures = 0;
    bool any = false;
    for (const auto make : tests) {
        const std::unique_ptr<QObject> test(make());
        const QString name = QString::fromLatin1(test->metaObject()->className()).section(QStringLiteral("::"), -1);
        if (!only.isEmpty() && name != only)
            continue;
        QStringList here = arguments;
        if (parts > 1) {
            const QStringList cases = testCases(name);
            QStringList chosen;
            for (qsizetype i = part - 1; i < cases.size(); i += parts)
                chosen.append(cases[i]);
            // QtTest told of no function runs them all.
            if (chosen.isEmpty()) {
                any = true;
                continue;
            }
            here += chosen;
        }
        any = true;
        failures += QTest::qExec(test.get(), here);
    }
    // A test left out of main.cpp must not pass for one that ran.
    if (!any) {
        std::fprintf(stderr, "No such test: %s\n", qPrintable(only));
        return 2;
    }
    return failures == 0 ? 0 : 1;
}

} // namespace Tests
