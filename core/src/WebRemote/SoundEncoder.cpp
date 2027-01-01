#include "SoundEncoder.h"

#include <QtEndian>

#include <FLAC/stream_encoder.h>
#include <opus.h>

#include <algorithm>
#include <array>
#include <memory>
#include <utility>
#include <vector>

#include "PcmDecoder.h"

namespace WebRemote {
namespace {

using Playback::PcmDecoder;
constexpr int kChannels = 2;
constexpr int kOpusPacketFrames = PcmDecoder::sampleRate / 50;
constexpr std::array formats {
    SoundFormatInfo { SoundFormat::Pcm, QLatin1String("pcm"), 0, 0, 0 },
    SoundFormatInfo { SoundFormat::Opus, QLatin1String("opus"), PcmDecoder::sampleRate,
        4 * kOpusPacketFrames, kOpusPacketFrames },
    SoundFormatInfo { SoundFormat::Flac, QLatin1String("flac"), PcmDecoder::sampleRate / 2, 0, 0 },
};

template <typename Int> void appendLittleEndian(QByteArray& bytes, Int value)
{
    const auto offset = bytes.size();
    bytes.resize(offset + sizeof(Int));
    qToLittleEndian(value, bytes.data() + offset);
}

constexpr auto oggCrcTable()
{
    std::array<quint32, 256> table {};
    for (quint32 index = 0; index < table.size(); ++index) {
        quint32 crc = index << 24;
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc << 1) ^ ((crc & 0x80000000) ? 0x04c11db7 : 0);
        table[index] = crc;
    }
    return table;
}

void appendOggPage(QByteArray& file, QByteArrayView packet, quint32 sequence, quint64 granule, char flags)
{
    static constexpr auto crcTable = oggCrcTable();
    const auto start = file.size();
    const auto fullSegments = packet.size() / 255;
    file.append("OggS", 4);
    file.append(char(0));
    file.append(flags);
    appendLittleEndian(file, granule);
    appendLittleEndian(file, quint32(1)); // One logical stream in each file.
    appendLittleEndian(file, sequence);
    const auto checksum = file.size();
    appendLittleEndian(file, quint32(0));
    file.append(char(fullSegments + 1));
    file.append(fullSegments, char(255));
    file.append(char(packet.size() % 255));
    file.append(packet.data(), packet.size());

    quint32 crc = 0;
    for (const auto byte : QByteArrayView(file).sliced(start))
        crc = (crc << 8) ^ crcTable[(crc >> 24) ^ quint8(byte)];
    qToLittleEndian(crc, file.data() + checksum);
}

QByteArray encodeOpus(const QByteArray& pcm)
{
    std::unique_ptr<OpusEncoder, decltype(&opus_encoder_destroy)> encoder(
        opus_encoder_create(PcmDecoder::sampleRate, kChannels, OPUS_APPLICATION_AUDIO, nullptr),
        opus_encoder_destroy);
    int lookahead = 0;
    if (!encoder || opus_encoder_ctl(encoder.get(), OPUS_SET_BITRATE(256000)) != OPUS_OK
        || opus_encoder_ctl(encoder.get(), OPUS_SET_VBR(1)) != OPUS_OK
        || opus_encoder_ctl(encoder.get(), OPUS_SET_BANDWIDTH(OPUS_BANDWIDTH_FULLBAND)) != OPUS_OK
        || opus_encoder_ctl(encoder.get(), OPUS_GET_LOOKAHEAD(&lookahead)) != OPUS_OK)
        return {};

    QByteArray head("OpusHead");
    head.append(char(1));
    head.append(char(kChannels));
    appendLittleEndian(head, quint16(lookahead));
    appendLittleEndian(head, quint32(PcmDecoder::sampleRate));
    appendLittleEndian(head, qint16(0)); // Output gain.
    head.append(char(0)); // Stereo mapping.
    constexpr QByteArrayView vendor("CloudMus");
    QByteArray tags("OpusTags");
    appendLittleEndian(tags, quint32(vendor.size()));
    tags.append(vendor.data(), vendor.size());
    appendLittleEndian(tags, quint32(0));

    QByteArray file;
    appendOggPage(file, head, 0, 0, 2);
    appendOggPage(file, tags, 1, 0, 0);
    const auto frames = pcm.size() / PcmDecoder::bytesPerFrame;
    const auto endGranule = frames + lookahead;
    quint32 sequence = 2;
    std::array<unsigned char, 1275> packet;
    for (qsizetype first = 0; first < endGranule; first += kOpusPacketFrames) {
        // Feed the lookahead as silence, then let Ogg trim the last packet.
        std::array<opus_int16, kOpusPacketFrames * kChannels> samples {};
        const auto count = std::clamp(frames - first, qsizetype(0), qsizetype(kOpusPacketFrames));
        qFromLittleEndian<opus_int16>(pcm.constData() + std::min(first, frames) * PcmDecoder::bytesPerFrame,
            count * kChannels, samples.data());
        const int size = opus_encode(encoder.get(), samples.data(), kOpusPacketFrames, packet.data(), packet.size());
        if (size < 0)
            return {};
        const auto next = first + kOpusPacketFrames;
        appendOggPage(file, QByteArrayView(reinterpret_cast<const char*>(packet.data()), size), sequence++,
            std::min(next, endGranule), next >= endGranule ? 4 : 0);
    }
    return file;
}

struct FlacOutput {
    QByteArray bytes;
    qsizetype position = 0;
};

QByteArray encodeFlac(const QByteArray& pcm)
{
    FlacOutput output;
    std::unique_ptr<FLAC__StreamEncoder, decltype(&FLAC__stream_encoder_delete)> encoder(
        FLAC__stream_encoder_new(), FLAC__stream_encoder_delete);
    const auto count = pcm.size() / PcmDecoder::bytesPerFrame;
    if (!encoder || !FLAC__stream_encoder_set_channels(encoder.get(), kChannels)
        || !FLAC__stream_encoder_set_bits_per_sample(encoder.get(), 16)
        || !FLAC__stream_encoder_set_sample_rate(encoder.get(), PcmDecoder::sampleRate)
        || !FLAC__stream_encoder_set_compression_level(encoder.get(), 5)
        || !FLAC__stream_encoder_set_total_samples_estimate(encoder.get(), count))
        return {};

    // The encoder seeks back to fill in STREAMINFO when it finishes.
    const auto write = [](const FLAC__StreamEncoder*, const FLAC__byte* buffer, size_t size, uint32_t, uint32_t,
                           void* data) {
        auto& out = *static_cast<FlacOutput*>(data);
        const auto end = out.position + qsizetype(size);
        if (end > out.bytes.size())
            out.bytes.resize(end);
        std::copy_n(buffer, size, out.bytes.data() + out.position);
        out.position = end;
        return FLAC__STREAM_ENCODER_WRITE_STATUS_OK;
    };
    const auto seek = [](const FLAC__StreamEncoder*, FLAC__uint64 offset, void* data) {
        auto& out = *static_cast<FlacOutput*>(data);
        if (offset > FLAC__uint64(out.bytes.size()))
            return FLAC__STREAM_ENCODER_SEEK_STATUS_ERROR;
        out.position = qsizetype(offset);
        return FLAC__STREAM_ENCODER_SEEK_STATUS_OK;
    };
    const auto tell = [](const FLAC__StreamEncoder*, FLAC__uint64* offset, void* data) {
        *offset = static_cast<FlacOutput*>(data)->position;
        return FLAC__STREAM_ENCODER_TELL_STATUS_OK;
    };
    if (FLAC__stream_encoder_init_stream(encoder.get(), write, seek, tell, nullptr, &output)
        != FLAC__STREAM_ENCODER_INIT_STATUS_OK)
        return {};

    std::vector<FLAC__int32> samples(count * kChannels);
    for (qsizetype index = 0; index < count * kChannels; ++index)
        samples[index] = qFromLittleEndian<qint16>(pcm.constData() + index * sizeof(qint16));
    if (!FLAC__stream_encoder_process_interleaved(encoder.get(), samples.data(), count)
        || !FLAC__stream_encoder_finish(encoder.get()))
        return {};
    return std::move(output.bytes);
}
} // namespace

const SoundFormatInfo& soundFormat(SoundFormat format)
{
    return formats[size_t(format)];
}

const SoundFormatInfo* soundFormat(QStringView name)
{
    const auto found = std::ranges::find_if(formats, [name](const auto& format) { return name == format.name; });
    return found == formats.end() ? nullptr : &*found;
}

bool isSpeakerFormat(QStringView name)
{
    const auto* format = soundFormat(name);
    return format && format->format != SoundFormat::Pcm;
}

QByteArray encodeSound(SoundFormat format, const QByteArray& pcm)
{
    switch (format) {
        case SoundFormat::Opus:
            return encodeOpus(pcm);
        case SoundFormat::Flac:
            return encodeFlac(pcm);
        case SoundFormat::Pcm:
            return pcm;
    }
    return {};
}

} // namespace WebRemote
