#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QStringList>

namespace WebRemote {

// The page's texts in English, as it asks for them (a test holds the two
// lists together).
QStringList pageTexts();

// The answer of /api/texts for a browser's Accept-Language.
QJsonObject translatedTexts(const QByteArray& acceptLanguage);

} // namespace WebRemote
