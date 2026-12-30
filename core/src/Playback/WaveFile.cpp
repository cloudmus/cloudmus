#include "WaveFile.h"

#include <QDataStream>
#include <QIODevice>

namespace Playback {

QByteArray waveHeader(quint16 channels, quint32 bytes)
{
    constexpr quint32 rate = 48000;
    const quint16 frameBytes = channels * 2;
    QByteArray header;
    QDataStream out(&header, QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    out.writeRawData("RIFF", 4);
    out << quint32(waveHeaderBytes - 8 + bytes);
    out.writeRawData("WAVEfmt ", 8);
    out << quint32(16) << quint16(1) << channels << rate << quint32(rate * frameBytes) << frameBytes << quint16(16);
    out.writeRawData("data", 4);
    out << bytes;
    return header;
}

} // namespace Playback
