#include "Season.h"

namespace Holiday {

bool isHoliday(const QDate& date)
{
    return (date.month() == 12 && date.day() >= 20) || (date.month() == 1 && date.day() <= 14);
}

bool isNow()
{
    bool set = false;
    const int wanted = qEnvironmentVariableIntValue("CLOUDMUS_HOLIDAY", &set);
    return set ? wanted != 0 : isHoliday(QDate::currentDate());
}

} // namespace Holiday
