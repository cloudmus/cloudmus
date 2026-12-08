#pragma once

#include <cmath>

namespace Ui {

// A download's progress on its way to the reported value: one response time
// in every view, the same at any frame rate.
inline double easeProgress(double shown, double reported, double dtMs)
{
    constexpr double kTimeConstantMs = 75;
    return shown + (reported - shown) * (1 - std::exp(-dtMs / kTimeConstantMs));
}

} // namespace Ui
