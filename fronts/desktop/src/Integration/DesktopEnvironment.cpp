#include "DesktopEnvironment.h"

#include <QString>

namespace Integration {

bool isGnomeDesktop()
{
    const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP");
    for (const char* name : { "GNOME", "Unity", "ubuntu" }) {
        if (desktop.contains(QLatin1String(name), Qt::CaseInsensitive))
            return true;
    }
    return false;
}

} // namespace Integration
