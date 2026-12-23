#pragma once

#include <QString>
#include <QStringList>

namespace Files {

// What's taken for a track among files, for picking one: lower case, no dot.
// The same as local-folder's metadata::mime() lists and MusicStorage.java's
// looksLikeAudio() takes.
inline QStringList audioExtensions()
{
    return QStringLiteral("mp3 mp2 flac ogg oga opus spx m4a m4b wav wma aac webm weba mka aif aiff aifc ape wv mpc "
                          "tta dsf dff ac3 eac3")
        .split(QLatin1Char(' '));
}

} // namespace Files
