#pragma once

#include <functional>

class QLineEdit;
class QString;

namespace Ui {

void configureTrackFilterField(QLineEdit* field, std::function<void(const QString&)> openSearch);

} // namespace Ui
