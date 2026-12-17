#include "Guests.h"

#include <QHash>

#include <algorithm>

namespace WebRemote {

const QStringList& animalEmojis()
{
    static const QStringList kAnimals {
        QStringLiteral("🦊"),
        QStringLiteral("🐱"),
        QStringLiteral("🐶"),
        QStringLiteral("🐻"),
        QStringLiteral("🐼"),
        QStringLiteral("🐨"),
        QStringLiteral("🐯"),
        QStringLiteral("🦁"),
        QStringLiteral("🐮"),
        QStringLiteral("🐷"),
        QStringLiteral("🐸"),
        QStringLiteral("🐵"),
        QStringLiteral("🐰"),
        QStringLiteral("🐹"),
        QStringLiteral("🐭"),
        QStringLiteral("🐺"),
        QStringLiteral("🦝"),
        QStringLiteral("🦔"),
        QStringLiteral("🦉"),
        QStringLiteral("🐧"),
        QStringLiteral("🦆"),
        QStringLiteral("🐢"),
        QStringLiteral("🐙"),
        QStringLiteral("🐳"),
        QStringLiteral("🐝"),
        QStringLiteral("🦋"),
        QStringLiteral("🦄"),
        QStringLiteral("🦕"),
    };
    return kAnimals;
}

bool isAllowedAnimal(const QString& emoji) { return !emoji.isEmpty() && animalEmojis().contains(emoji); }

QString fallbackAnimal(const QString& seed)
{
    const QStringList& animals = animalEmojis();
    if (animals.isEmpty())
        return { };
    const size_t hash = qHash(seed);
    return animals.at(qsizetype(hash % size_t(animals.size())));
}

bool isValidClientId(QByteArrayView value)
{
    if (value.size() < 8 || value.size() > 64)
        return false;
    return std::all_of(value.begin(), value.end(), [](char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-'
            || ch == '_';
    });
}

QString normalizePeerIp(const QHostAddress& peer)
{
    if (peer.isNull())
        return { };
    bool ok = false;
    const quint32 v4 = peer.toIPv4Address(&ok);
    const QHostAddress normalized = ok ? QHostAddress(v4) : peer;
    if (normalized.isNull() || normalized.isLoopback())
        return { };
    return normalized.toString();
}

} // namespace WebRemote
