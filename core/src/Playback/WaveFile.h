#pragma once

#include <QByteArray>

namespace Playback {

inline constexpr qint64 waveHeaderBytes = 44;
// Of 48 kHz and 16 bits, with so many bytes of sound after it.
QByteArray waveHeader(quint16 channels, quint32 bytes);

} // namespace Playback
