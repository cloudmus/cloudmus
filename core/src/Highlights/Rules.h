#pragma once

#include <functional>
#include <optional>

#include "ReleaseFeed.h"

namespace Config {
class Settings;
}

namespace Highlights {

// A dev build counts as the release it is built on.
Update::Version baseVersion(const Update::Version& version);

// Releases whose slides are shown after an update: (seen, current] when
// `seen` is set and older than `current`, or `current`'s own minor series up
// to `current` when `seen` is unset.
std::function<bool(const Update::Version&)> afterUpdateFilter(
    const Update::Version& current, const std::optional<Update::Version>& seen);

// Releases in `current`'s own minor series up to `current` (for the menu).
std::function<bool(const Update::Version&)> minorSeriesFilter(const Update::Version& current);

enum class StartupAction {
    Ignore,
    RememberOnly,
    Fetch,
};

// What showAfterUpdate() does at startup.
StartupAction startupAction(const std::optional<Update::Version>& current, const std::optional<Update::Version>& seen,
    bool newInstall, bool checkDevBuilds);

// Saves `version` as seen, never moving `highlights/seenVersion` backwards.
void rememberSeen(Config::Settings& settings, const Update::Version& version);

} // namespace Highlights
