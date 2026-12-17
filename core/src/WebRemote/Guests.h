#pragma once

#include <QByteArrayView>
#include <QHostAddress>
#include <QString>
#include <QStringList>

namespace WebRemote {

// Shared presentation rules for connected remote guests across desktop and mobile.
inline constexpr int kInlineGuestLimit = 3;
inline constexpr int kActivityDisplayMinSeconds = 1;
inline constexpr int kActivityDisplayMaxSeconds = 10;
inline constexpr int kActivityDisplayDefaultSeconds = 2;

// Allowed animal emojis for guest avatars (single-codepoint emojis supported
// across Linux, Windows, macOS and Android emoji fonts).
const QStringList& animalEmojis();

bool isAllowedAnimal(const QString& emoji);

// Deterministic animal from the catalog when a client didn't supply a valid one.
QString fallbackAnimal(const QString& seed);

// ASCII base64url/token client identifier (8..64 chars).
bool isValidClientId(QByteArrayView value);

// Normalized IPv4 address for blocking, or empty for loopback / invalid peers
// (never IP-ban localhost so local testing tabs stay independent).
QString normalizePeerIp(const QHostAddress& peer);

} // namespace WebRemote
