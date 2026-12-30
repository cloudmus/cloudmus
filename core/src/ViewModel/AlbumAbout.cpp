#include "AlbumAbout.h"

#include <QRegularExpression>

#include "OpenArtist.h"

namespace ViewModel {

AlbumAbout albumAbout(const Playlist& playlist)
{
    if (playlist.kind != QStringLiteral("album"))
        return { };
    AlbumAbout about { playlist.description.value_or(QString()),
        OpenArtist::webLinks(playlist.links.value_or(QList<ArtistLink>())) };
    // Folded to a few lines, a text would spend them on its empty ones.
    static const QRegularExpression emptyLines(QStringLiteral("\\s*\\n\\s*\\n\\s*"));
    about.description.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    about.description.replace(emptyLines, QStringLiteral("\n\n"));
    about.description = about.description.trimmed();
    return about;
}

} // namespace ViewModel
