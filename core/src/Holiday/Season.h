#pragma once

#include <QDate>

namespace Holiday {

// December 20 to the end of January, every year.
bool isHoliday(const QDate& date);

// Whether it's on today. CLOUDMUS_HOLIDAY=1 or 0 says so instead of the date.
bool isNow();

} // namespace Holiday
