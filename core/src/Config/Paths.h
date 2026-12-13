#pragma once

#include <QProcessEnvironment>
#include <QString>

namespace Config {

// The parent directory of cloudmus/ for configuration and saved data.
QString configHome();

// <state home>/cloudmus/fronts/qt: debug.log and crashes/. The state home is
// an absolute $XDG_STATE_HOME or the platform default: ~/Library/Logs on
// macOS and ~/.local/state on Linux. Windows continues to use %LOCALAPPDATA%.
QString stateDir();

QString stateHomeFor(const QString& xdgStateHome, const QString& defaultStateHome);

struct MacStoragePaths {
    QString preferencesDir;
    QString legacyConfigDir;
    QString legacyCacheDir;
    QString legacyStateDir;
    QString configDir;
    QString cacheDir;
    QString stateDir;
};

// Moves CloudMus data from the older macOS locations before any consumer
// opens it. Existing destination files win and conflicting sources stay.
void migrateMacStorage();
void migrateMacStorage(const MacStoragePaths& paths, const QProcessEnvironment& environment);

// Earlier versions kept debug.log, crashes/ (with the crash service's unsent
// events) and the AppImage's asan.log.* under the config directory. Moves
// them to the state directory; whatever is already there stays, and nothing
// is deleted (an emptied old directory aside). Run before anything opens
// them, so before logging starts.
void migrateLegacyState();
void migrateLegacyState(const QString& configDir, const QString& stateDir);

} // namespace Config
