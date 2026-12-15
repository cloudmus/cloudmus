#pragma once

#include <QByteArray>
#include <QString>

namespace WebRemote {

// 128 random bits from the system's generator, base64url without padding. Never logged.
QString newKey();

// Whether an Authorization header ("Bearer <key>") carries `key`, in a time
// that doesn't depend on where they differ. Never for an empty key.
bool authorizes(const QByteArray& authorization, const QString& key);

} // namespace WebRemote
