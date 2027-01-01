#pragma once

#include <QByteArray>
#include <QString>

namespace WebRemote {

enum class SoundFormat { Pcm, Opus, Flac };

struct SoundFormatInfo {
    SoundFormat format;
    QLatin1StringView name;
    int chunk;
    int lead;
    int tail;
};

inline constexpr auto defaultSpeakerFormat = SoundFormat::Opus;
const SoundFormatInfo& soundFormat(SoundFormat format);
const SoundFormatInfo* soundFormat(QStringView name);
bool isSpeakerFormat(QStringView name);

// Opus needs the whole padded window (lead, chunk and tail). FLAC gets
// only the valid samples of its chunk. PCM is 48 kHz stereo s16le.
QByteArray encodeSound(SoundFormat format, const QByteArray& pcm);

} // namespace WebRemote
