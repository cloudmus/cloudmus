#include "QmlErrors.h"

#include <QRegularExpression>

namespace Ui {

namespace {

// What a failed load of a picture or a network call says, wherever it comes
// from: expected, never ours to report.
const QRegularExpression& expectedFailure()
{
    static const QRegularExpression pattern(
        QStringLiteral("QML (Animated)?Image:|Error transferring|Host .* not found|timed out|Cannot open:|"
                       "Remote host closed|network request failed|Network is unreachable"),
        QRegularExpression::CaseInsensitiveOption);
    return pattern;
}

const QRegularExpression& programmingError()
{
    static const QRegularExpression pattern(QStringLiteral(
        "\\b(TypeError|ReferenceError|RangeError|SyntaxError|URIError|EvalError)\\b|"
        "is not a function|is not defined|is not a type|is not installed|Cannot read property|Cannot call method|"
        "Cannot assign to|Cannot instantiate|Binding loop|Unable to assign|unavailable"));
    return pattern;
}

// A binding that meets a replica not yet connected (or just lost) gets
// undefined for a moment: the assignment is refused, and the next value
// is fine. Not a bug to report.
const QRegularExpression& passingEmptiness()
{
    static const QRegularExpression pattern(QStringLiteral("Unable to assign \\[(undefined|null)\\]"));
    return pattern;
}

} // namespace

bool isReportableQmlError(const QQmlError& error)
{
    // Only our own module's files: Qt's controls have errors of their own,
    // which aren't ours to fix.
    const QUrl url = error.url();
    if (url.scheme() != QLatin1String("qrc") || !url.path().contains(QLatin1String("/Cloudmus/Mobile/")))
        return false;
    const QString message = error.description();
    if (expectedFailure().match(message).hasMatch() || passingEmptiness().match(message).hasMatch())
        return false;
    return programmingError().match(message).hasMatch();
}

} // namespace Ui
