#include "Paths.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace Config {

namespace {

constexpr char kSubdirectory[] = "/cloudmus/fronts/qt";
#ifdef Q_OS_MACOS
constexpr char kMacStateSubdirectory[] = "/Library/Logs";
#endif

QString legacyDir()
{
    return configHome() + QLatin1String(kSubdirectory);
}

// Moves source to target: as it is when the target is free, entry by entry
// when both are directories (an old version run after the migration makes a
// new crashes/ next to the moved one), and not at all when a file is in the
// way.
void moveInto(const QString& source, const QString& target)
{
    if (!QFileInfo::exists(target)) {
        // Fails across filesystems: then it stays where it is.
        QDir().rename(source, target);
        return;
    }
    if (!QFileInfo(source).isDir() || !QFileInfo(target).isDir())
        return;
    const QDir sourceDir(source);
    const QDir targetDir(target);
    const QStringList names
        = sourceDir.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    for (const QString& name : names)
        moveInto(sourceDir.filePath(name), targetDir.filePath(name));
    // Only when nothing is left in it.
    QDir().rmdir(source);
}

void moveStorageDir(const QString& source, const QString& target)
{
    if (QDir(source).exists() && QDir().mkpath(QFileInfo(target).absolutePath()))
        moveInto(source, target);
}

} // namespace

QString configHome()
{
#ifdef Q_OS_MACOS
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
#else
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
#endif
}

QString stateHomeFor(const QString& xdgStateHome, const QString& defaultStateHome)
{
    if (QDir::isAbsolutePath(xdgStateHome))
        return QDir::cleanPath(xdgStateHome);
    return QDir::cleanPath(defaultStateHome);
}

QString stateDir()
{
#ifdef Q_OS_WIN
    const QString home = configHome();
#else
#ifdef Q_OS_MACOS
    const QString defaultStateHome = QDir::homePath() + QLatin1String(kMacStateSubdirectory);
#else
    const QString defaultStateHome = QDir::homePath() + QStringLiteral("/.local/state");
#endif
    const QString home = QStandardPaths::isTestModeEnabled()
        ? QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/state")
        : stateHomeFor(qEnvironmentVariable("XDG_STATE_HOME"), defaultStateHome);
#endif
    return home + QLatin1String(kSubdirectory);
}

void migrateMacStorage()
{
#ifdef Q_OS_MACOS
    const QString home = QDir::homePath();
    migrateMacStorage({
        .preferencesDir = home + QStringLiteral("/Library/Preferences/cloudmus"),
        .legacyConfigDir = home + QStringLiteral("/.config/cloudmus"),
        .legacyCacheDir = home + QStringLiteral("/.cache/cloudmus"),
        .legacyStateDir = home + QStringLiteral("/.local/state/cloudmus"),
        .configDir = configHome() + QStringLiteral("/cloudmus"),
        .cacheDir = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/cloudmus"),
        .stateDir = home + QLatin1String(kMacStateSubdirectory) + QStringLiteral("/cloudmus"),
    }, QProcessEnvironment::systemEnvironment());
#endif
}

void migrateMacStorage(const MacStoragePaths& paths, const QProcessEnvironment& environment)
{
    // Empty counts as unset, as it does for the backends.
    const auto isSet = [&environment](const char* name) { return !environment.value(QLatin1String(name)).isEmpty(); };
    moveStorageDir(paths.preferencesDir, paths.configDir);
    if (!isSet("XDG_CONFIG_HOME"))
        moveStorageDir(paths.legacyConfigDir, paths.configDir);
    if (!isSet("XDG_CACHE_HOME"))
        moveStorageDir(paths.legacyCacheDir, paths.cacheDir);
    if (!isSet("XDG_STATE_HOME"))
        moveStorageDir(paths.legacyStateDir, paths.stateDir);
}

void migrateLegacyState() { migrateLegacyState(legacyDir(), stateDir()); }

void migrateLegacyState(const QString& configDir, const QString& stateDir)
{
    if (QDir::cleanPath(configDir) == QDir::cleanPath(stateDir))
        return;
    const QDir from(configDir);
    if (!from.exists())
        return;
    QStringList names { QStringLiteral("debug.log"), QStringLiteral("crashes") };
    names += from.entryList({ QStringLiteral("asan.log.*") }, QDir::Files);
    QDir().mkpath(stateDir);
    const QDir to(stateDir);
    for (const QString& name : names) {
        if (QFileInfo::exists(from.filePath(name)))
            moveInto(from.filePath(name), to.filePath(name));
    }
}

} // namespace Config
