#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include "Paths.h"

namespace Tests {

class PathsTest : public QObject {
    Q_OBJECT

private:
    static void write(const QString& path, const QByteArray& content = "x")
    {
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(content);
    }

    static QByteArray read(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    static Config::MacStoragePaths macStoragePaths(const QTemporaryDir& root)
    {
        return {
            .preferencesDir = root.filePath(QStringLiteral("Library/Preferences/cloudmus")),
            .legacyConfigDir = root.filePath(QStringLiteral(".config/cloudmus")),
            .legacyCacheDir = root.filePath(QStringLiteral(".cache/cloudmus")),
            .legacyStateDir = root.filePath(QStringLiteral(".local/state/cloudmus")),
            .configDir = root.filePath(QStringLiteral("Library/Application Support/cloudmus")),
            .cacheDir = root.filePath(QStringLiteral("Library/Caches/cloudmus")),
            .stateDir = root.filePath(QStringLiteral("Library/Logs/cloudmus")),
        };
    }

private slots:
    void theStateHomeIsXdgStateHomeWhenAbsolute()
    {
        for (const QString& fallback :
            { QStringLiteral("/home/me/.local/state"), QStringLiteral("/Users/me/Library/Logs") }) {
            QCOMPARE(Config::stateHomeFor(QStringLiteral("/var/state"), fallback), QStringLiteral("/var/state"));
        }
    }

    void theStateHomeFallsBackToThePlatformDefault()
    {
        // Unset, empty, and the relative value the XDG spec says to ignore.
        for (const QString& value : { QString(), QStringLiteral("state"), QStringLiteral("./state") }) {
            QCOMPARE(Config::stateHomeFor(value, QStringLiteral("/home/me/.local/state")),
                QStringLiteral("/home/me/.local/state"));
            QCOMPARE(Config::stateHomeFor(value, QStringLiteral("/Users/me/Library/Logs")),
                QStringLiteral("/Users/me/Library/Logs"));
        }
    }

    void theStateDirIsNeverTheRealOneInTests()
    {
        // Test mode sends it to a throwaway place, like every other location.
        QVERIFY(Config::stateDir().endsWith(QStringLiteral("/cloudmus/fronts/qt")));
#ifndef Q_OS_WIN
        QVERIFY2(Config::stateDir().contains(QStringLiteral(".qttest")), qPrintable(Config::stateDir()));
#endif
    }

    void macMigrationWithNothingToMoveCreatesNothing()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        Config::migrateMacStorage(macStoragePaths(root), { });
        QVERIFY(QDir(root.path()).isEmpty());
    }

    void macMigrationKeepsExistingFiles()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto paths = macStoragePaths(root);
        const auto config = QStringLiteral("/fronts/qt/config.ini");
        const auto history = QStringLiteral("/fronts/qt/history.json");
        write(paths.configDir + config, "current");
        write(paths.preferencesDir + config, "old preferences");
        write(paths.legacyConfigDir + config, "old xdg config");
        write(paths.preferencesDir + history, "history");

        Config::migrateMacStorage(paths, { });

        QCOMPARE(read(paths.configDir + config), QByteArray("current"));
        QCOMPARE(read(paths.preferencesDir + config), QByteArray("old preferences"));
        QCOMPARE(read(paths.legacyConfigDir + config), QByteArray("old xdg config"));
        QCOMPARE(read(paths.configDir + history), QByteArray("history"));
        QVERIFY(!QFile::exists(paths.preferencesDir + history));
    }

    void macMigrationMergesBothConfigSourcesBeforeMovingLegacyLogs()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto paths = macStoragePaths(root);
        const auto config = QStringLiteral("/fronts/qt/config.ini");
        const auto history = QStringLiteral("/fronts/qt/history.json");
        const auto token = QStringLiteral("/yandex/token.json");
        const auto cache = QStringLiteral("/yandex/cache.json");
        const auto log = QStringLiteral("/fronts/qt/debug.log");
        const auto crash = QStringLiteral("/fronts/qt/crashes/report.txt");
        write(paths.preferencesDir + config, "settings");
        write(paths.preferencesDir + log, "log");
        write(paths.legacyConfigDir + history, "history");
        write(paths.legacyConfigDir + token, "token");
        write(paths.legacyCacheDir + cache, "cache");
        write(paths.legacyStateDir + crash, "crash");
#ifdef Q_OS_UNIX
        const auto privatePermissions = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
        QVERIFY(QFile::setPermissions(paths.preferencesDir + config, privatePermissions));
        QVERIFY(QFile::setPermissions(paths.legacyConfigDir + token, privatePermissions));
#endif
        const auto configPermissions = QFile::permissions(paths.preferencesDir + config);
        const auto tokenPermissions = QFile::permissions(paths.legacyConfigDir + token);

        Config::migrateMacStorage(paths, { });
        const auto frontDir = QStringLiteral("/fronts/qt");
        Config::migrateLegacyState(paths.configDir + frontDir, paths.stateDir + frontDir);

        QCOMPARE(read(paths.configDir + config), QByteArray("settings"));
        QCOMPARE(read(paths.configDir + history), QByteArray("history"));
        QCOMPARE(read(paths.configDir + token), QByteArray("token"));
        QCOMPARE(QFile::permissions(paths.configDir + config), configPermissions);
        QCOMPARE(QFile::permissions(paths.configDir + token), tokenPermissions);
        QCOMPARE(read(paths.cacheDir + cache), QByteArray("cache"));
        QCOMPARE(read(paths.stateDir + log), QByteArray("log"));
        QCOMPARE(read(paths.stateDir + crash), QByteArray("crash"));
        QVERIFY(!QFile::exists(paths.configDir + log));
        QVERIFY(!QDir(paths.preferencesDir).exists());
        QVERIFY(!QDir(paths.legacyConfigDir).exists());
        QVERIFY(!QDir(paths.legacyCacheDir).exists());
        QVERIFY(!QDir(paths.legacyStateDir).exists());
    }

    void macMigrationSkipsXdgDefaultsWhenTheirVariablesAreSet()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto paths = macStoragePaths(root);
        const auto file = QStringLiteral("/user-data");
        write(paths.preferencesDir + file, "preferences");
        write(paths.legacyConfigDir + file, "config");
        write(paths.legacyCacheDir + file, "cache");
        write(paths.legacyStateDir + file, "state");

        QProcessEnvironment environment;
        environment.insert(QStringLiteral("XDG_CONFIG_HOME"), root.filePath(QStringLiteral("xdg-config")));
        environment.insert(QStringLiteral("XDG_CACHE_HOME"), root.filePath(QStringLiteral("xdg-cache")));
        environment.insert(QStringLiteral("XDG_STATE_HOME"), root.filePath(QStringLiteral("xdg-state")));
        Config::migrateMacStorage(paths, environment);

        QCOMPARE(read(paths.configDir + file), QByteArray("preferences"));
        QCOMPARE(read(paths.legacyConfigDir + file), QByteArray("config"));
        QCOMPARE(read(paths.legacyCacheDir + file), QByteArray("cache"));
        QCOMPARE(read(paths.legacyStateDir + file), QByteArray("state"));
        QVERIFY(!QDir(paths.cacheDir).exists());
        QVERIFY(!QDir(paths.stateDir).exists());

        // Set to nothing is not set.
        environment.insert(QStringLiteral("XDG_CACHE_HOME"), QString());
        Config::migrateMacStorage(paths, environment);
        QCOMPARE(read(paths.cacheDir + file), QByteArray("cache"));
    }

    void migrationMovesLogCrashesAndAsanReports()
    {
        QTemporaryDir root;
        const QString from = root.filePath(QStringLiteral("config"));
        const QString to = root.filePath(QStringLiteral("state"));
        write(from + QStringLiteral("/debug.log"), "log");
        write(from + QStringLiteral("/crashes/crash-1.reported.txt"), "report");
        write(from + QStringLiteral("/crashes/sentry/a.run/b.envelope"), "event");
        write(from + QStringLiteral("/asan.log.123"), "asan");
        write(from + QStringLiteral("/config.ini"), "settings");

        Config::migrateLegacyState(from, to);

        QCOMPARE(read(to + QStringLiteral("/debug.log")), QByteArray("log"));
        QCOMPARE(read(to + QStringLiteral("/crashes/crash-1.reported.txt")), QByteArray("report"));
        QCOMPARE(read(to + QStringLiteral("/crashes/sentry/a.run/b.envelope")), QByteArray("event"));
        QCOMPARE(read(to + QStringLiteral("/asan.log.123")), QByteArray("asan"));
        // Not ours to move, and the old places are empty now.
        QCOMPARE(read(from + QStringLiteral("/config.ini")), QByteArray("settings"));
        QVERIFY(!QFile::exists(from + QStringLiteral("/debug.log")));
        QVERIFY(!QFile::exists(from + QStringLiteral("/crashes")));
        QVERIFY(!QFile::exists(from + QStringLiteral("/asan.log.123")));
    }

    void migrationKeepsWhatIsAlreadyThereAndMergesCrashDirectories()
    {
        QTemporaryDir root;
        const QString from = root.filePath(QStringLiteral("config"));
        const QString to = root.filePath(QStringLiteral("state"));
        write(from + QStringLiteral("/debug.log"), "old log");
        write(to + QStringLiteral("/debug.log"), "new log");
        write(from + QStringLiteral("/crashes/crash-1.reported.txt"), "old");
        write(from + QStringLiteral("/crashes/crash-2.txt"), "clash old");
        write(to + QStringLiteral("/crashes/crash-2.txt"), "clash new");
        write(to + QStringLiteral("/crashes/crash-3.txt"), "new");

        Config::migrateLegacyState(from, to);

        // A file in the way stays, with the old one beside it, undeleted.
        QCOMPARE(read(to + QStringLiteral("/debug.log")), QByteArray("new log"));
        QCOMPARE(read(from + QStringLiteral("/debug.log")), QByteArray("old log"));
        QCOMPARE(read(to + QStringLiteral("/crashes/crash-2.txt")), QByteArray("clash new"));
        QCOMPARE(read(from + QStringLiteral("/crashes/crash-2.txt")), QByteArray("clash old"));
        // A directory in the way is merged.
        QCOMPARE(read(to + QStringLiteral("/crashes/crash-1.reported.txt")), QByteArray("old"));
        QCOMPARE(read(to + QStringLiteral("/crashes/crash-3.txt")), QByteArray("new"));
    }

    void migrationDoesNothingWhenBothAreTheSameDirectory()
    {
        QTemporaryDir root;
        write(root.filePath(QStringLiteral("debug.log")), "log");
        Config::migrateLegacyState(root.path(), root.path() + QStringLiteral("/"));
        QCOMPARE(read(root.filePath(QStringLiteral("debug.log"))), QByteArray("log"));
    }

    void migrationWithNothingToMoveCreatesNothingElse()
    {
        QTemporaryDir root;
        Config::migrateLegacyState(root.filePath(QStringLiteral("missing")), root.filePath(QStringLiteral("state")));
        QVERIFY(!QFile::exists(root.filePath(QStringLiteral("state"))));
        // An existing but empty config dir: the state dir is made, empty.
        QVERIFY(QDir().mkpath(root.filePath(QStringLiteral("config"))));
        Config::migrateLegacyState(root.filePath(QStringLiteral("config")), root.filePath(QStringLiteral("state")));
        QVERIFY(QDir(root.filePath(QStringLiteral("state"))).isEmpty());
    }

    void migrationIsIdempotent()
    {
        QTemporaryDir root;
        const QString from = root.filePath(QStringLiteral("config"));
        const QString to = root.filePath(QStringLiteral("state"));
        write(from + QStringLiteral("/debug.log"), "log");
        Config::migrateLegacyState(from, to);
        Config::migrateLegacyState(from, to);
        QCOMPARE(read(to + QStringLiteral("/debug.log")), QByteArray("log"));
    }
};

QObject* makePathsTest() { return new PathsTest; }

} // namespace Tests

#include "PathsTest.moc"
