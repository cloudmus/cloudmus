#include "Rules.h"

#include "Settings.h"

namespace Highlights {

Update::Version baseVersion(const Update::Version& version)
{
    Update::Version base = version;
    base.dev = false;
    return base;
}

std::function<bool(const Update::Version&)> afterUpdateFilter(
    const Update::Version& current, const std::optional<Update::Version>& seen)
{
    const Update::Version target = baseVersion(current);
    if (seen && baseVersion(*seen) < target) {
        const Update::Version floor = baseVersion(*seen);
        return [floor, target](
                   const Update::Version& release) { return !release.dev && release > floor && release <= target; };
    }
    return minorSeriesFilter(target);
}

std::function<bool(const Update::Version&)> minorSeriesFilter(const Update::Version& current)
{
    const Update::Version target = baseVersion(current);
    return [target](const Update::Version& release) {
        return !release.dev && release.major == target.major && release.minor == target.minor
            && release.patch <= target.patch;
    };
}

StartupAction startupAction(const std::optional<Update::Version>& current, const std::optional<Update::Version>& seen,
    bool newInstall, bool checkDevBuilds)
{
    if (!current || (current->dev && !checkDevBuilds))
        return StartupAction::Ignore;
    if (newInstall)
        return StartupAction::RememberOnly;
    if (seen && baseVersion(*seen) >= baseVersion(*current))
        return StartupAction::Ignore;
    return StartupAction::Fetch;
}

void rememberSeen(Config::Settings& settings, const Update::Version& version)
{
    const Update::Version target = baseVersion(version);
    const std::optional<Update::Version> existing = Update::parseVersion(settings.highlightsSeenVersion());
    if (existing && baseVersion(*existing) >= target)
        return;
    settings.setHighlightsSeenVersion(target.toString());
}

} // namespace Highlights
