#include "ImageCaption.h"

#include <QVariantMap>

namespace Covers {

QList<ImageCaption::Line> ImageCaption::lines() const
{
    QList<Line> result;
    auto add = [&result](Target target, const char* icon, const QString& text) {
        if (!text.isEmpty())
            result.append({ target, QString::fromLatin1(icon), text });
    };
    switch (kind) {
        case Kind::Artist:
            add(Target::Artist, "person", title);
            break;
        case Kind::Album:
            add(Target::Album, "album", title);
            add(Target::Artist, "person", artist);
            break;
        case Kind::Track:
            add(Target::Track, "music_note", title);
            add(Target::Artist, "person", artist);
            add(Target::Album, "album", album);
            break;
    }
    return result;
}

QVariantList ImageCaption::linesVariant() const
{
    QVariantList result;
    for (const Line& line : lines()) {
        const char* target = line.target == Target::Artist ? "artist"
            : line.target == Target::Album                 ? "album"
                                                           : "track";
        result.append(QVariantMap { { QStringLiteral("target"), QString::fromLatin1(target) },
            { QStringLiteral("icon"), line.icon }, { QStringLiteral("text"), line.text } });
    }
    return result;
}

} // namespace Covers
