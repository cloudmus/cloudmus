#pragma once

#include "LoaderStyle.h"

namespace Ui {

// A download's progress on its way to the reported value: one response time
// in every view, the same at any frame rate (and the loader's: LoaderStyle.h).
inline double easeProgress(double shown, double reported, double dtMs)
{
    return Loader::easeProgress(shown, reported, dtMs);
}

} // namespace Ui
