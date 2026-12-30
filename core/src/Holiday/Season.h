#pragma once

#include <QDate>

namespace Holiday {

// December 20 to January 14 (the old New Year), every year.
bool isHoliday(const QDate& date);

// Whether it's on today. CLOUDMUS_HOLIDAY=1 or 0 says so instead of the date.
bool isNow();

} // namespace Holiday
