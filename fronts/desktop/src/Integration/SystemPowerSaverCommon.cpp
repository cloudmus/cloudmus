#include "SystemPowerSaver.h"

Q_LOGGING_CATEGORY(lcSystemPowerSaver, "cloudmus.integration.powersaver")

namespace Integration {

SystemPowerSaver& SystemPowerSaver::instance()
{
    static SystemPowerSaver instance;
    return instance;
}

void SystemPowerSaver::set(bool saving)
{
    if (saving == saving_)
        return;
    saving_ = saving;
    qCDebug(lcSystemPowerSaver) << "Power saving mode:" << (saving ? "on" : "off");
    emit changed();
}

} // namespace Integration
