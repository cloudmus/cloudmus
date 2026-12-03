#pragma once

#include <QQmlError>

namespace Ui {

// Whether an error the QML engine reported is a bug in our QML, worth a
// crash report — rather than the network failing or a picture that isn't
// there, which the app lives with and the log keeps. An allow list: only a
// JavaScript error (TypeError, ReferenceError, "is not a function"), a
// binding loop or a wrong assignment, in a file of ours.
bool isReportableQmlError(const QQmlError& error);

} // namespace Ui
