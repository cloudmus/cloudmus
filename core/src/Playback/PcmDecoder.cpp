#include "PcmDecoder.h"

#include <QDir>
#include <QFileInfo>
#include <QtEndian>
#include <QUrl>

#include <clocale>

#include <mpv/client.h>

#include "AudioPlayer.h"
#include "StreamDownload.h"
#include "StreamRelay.h"

namespace Playback {

PcmDecoder::PcmDecoder(const QString& scratchDirectory, QObject* parent)
    : QObject(parent)
    , scratchDirectory_(scratchDirectory)
{
    progressTimer_.setInterval(40);
    connect(&progressTimer_, &QTimer::timeout, this, &PcmDecoder::updateProgress);
}

PcmDecoder::~PcmDecoder() { cancel(); }

void PcmDecoder::decodeFile(const QString& path)
{
    cancel();
    const QFileInfo file(path);
    if (!file.isFile()) {
        fail(QStringLiteral("Audio input is not a regular file"));
        return;
    }
    start(QDir::toNativeSeparators(file.absoluteFilePath()));
}

void PcmDecoder::decodeInput(const QString& input)
{
    const QUrl url(input);
#ifdef Q_OS_ANDROID
    if (url.scheme() == QStringLiteral("content") && contentOpener_) {
        cancel();
        start(input);
        return;
    }
#endif
    if (url.scheme() == QStringLiteral("http") && url.host() == QStringLiteral("127.0.0.1")) {
        cancel();
        start(input);
    } else {
        decodeFile(url.isLocalFile() ? url.toLocalFile() : input);
    }
}

void PcmDecoder::decodeDownload(StreamDownload* download)
{
    cancel();
    if (!download || download->isAbandoned()) {
        fail(QStringLiteral("Audio download is unavailable"));
        return;
    }
    abandonedConnection_ = connect(
        download, &StreamDownload::abandoned, this, [this] { fail(QStringLiteral("Audio download was abandoned")); });
    destroyedConnection_
        = connect(download, &QObject::destroyed, this, [this] { fail(QStringLiteral("Audio download was removed")); });
    relay_ = std::make_unique<StreamRelay>();
    start(relay_->urlFor(download).toString());
}

void PcmDecoder::start(const QString& input)
{
    outputDirectory_ = std::make_unique<QTemporaryDir>(
        QDir(scratchDirectory_).absoluteFilePath(QStringLiteral("cloudmus-pcm-XXXXXX")));
    if (!outputDirectory_->isValid()) {
        fail(outputDirectory_->errorString());
        return;
    }
    output_.setFileName(outputDirectory_->filePath(QStringLiteral("decoded.wav")));

    // Like AudioPlayer and AudioFileProbe, libmpv needs the C numeric locale.
    std::setlocale(LC_NUMERIC, "C");
    mpv_ = mpv_create();
    if (!mpv_) {
        fail(QStringLiteral("Could not create the PCM decoder"));
        return;
    }

    // Only an mpv with Lua has this one, and only it needs it: the pinned
    // builds (packaging/mpv/build-deps.sh) go without.
    mpv_set_option_string(mpv_, "ytdl", "no");

    const QByteArray outputPath = QDir::toNativeSeparators(output_.fileName()).toUtf8();
    const QByteArray rate = QByteArray::number(sampleRate);
    // ao=pcm is untimed with video disabled. It writes its own WAVE header
    // without an FFmpeg encoder or muxer. The final header lets us detect
    // short disk writes, which the output driver doesn't report as errors.
    const std::pair<const char*, const char*> options[] = {
        { "config", "no" },
        { "vid", "no" },
        { "audio-display", "no" },
        { "ao", "pcm" },
        { "audio-fallback-to-null", "no" },
        { "ao-pcm-file", outputPath.constData() },
        { "ao-pcm-waveheader", "yes" },
        { "audio-samplerate", rate.constData() },
        { "audio-format", "s16" },
        { "audio-channels", "stereo" },
        { "gapless-audio", "no" },
        { "cache-pause", "no" },
    };
    for (const auto& [name, value] : options) {
        if (const int error = mpv_set_option_string(mpv_, name, value); error < 0) {
            fail(QStringLiteral("%1: %2").arg(QString::fromLatin1(name), QString::fromUtf8(mpv_error_string(error))));
            return;
        }
    }
    if (const int error = mpv_initialize(mpv_); error < 0) {
        fail(QString::fromUtf8(mpv_error_string(error)));
        return;
    }
#ifdef Q_OS_ANDROID
    if (contentOpener_)
        AudioPlayer::registerContentInput(mpv_, &contentOpener_);
#endif
    mpv_set_wakeup_callback(mpv_, &PcmDecoder::mpvWakeup, this);
    mpv_request_log_messages(mpv_, "error");
    const QByteArray url = input.toUtf8();
    const char* args[] = { "loadfile", url.constData(), nullptr };
    if (const int error = mpv_command_async(mpv_, 1, args); error < 0) {
        fail(QString::fromUtf8(mpv_error_string(error)));
        return;
    }
    progressTimer_.start();
}

void PcmDecoder::destroyMpv()
{
    progressTimer_.stop();
    if (mpv_) {
        mpv_set_wakeup_callback(mpv_, nullptr, nullptr);
        mpv_terminate_destroy(mpv_);
        mpv_ = nullptr;
    }
    disconnect(abandonedConnection_);
    disconnect(destroyedConnection_);
    relay_.reset();
}

void PcmDecoder::cancel()
{
    destroyMpv();
    output_.close();
    outputDirectory_.reset();
    dataOffset_ = 0;
    reportedFrames_ = 0;
    totalFrames_.reset();
    lastError_.clear();
}

qint64 PcmDecoder::availableFrames() const
{
    return dataOffset_ > 0 ? qMax(qint64(0), (output_.size() - dataOffset_) / bytesPerFrame) : 0;
}

QByteArray PcmDecoder::readFrames(qint64 firstFrame, qint64 frameCount)
{
    if (firstFrame < 0 || frameCount <= 0)
        return { };
    const qint64 available = availableFrames();
    if (firstFrame >= available || !output_.seek(dataOffset_ + firstFrame * bytesPerFrame))
        return { };
    return output_.read(qMin(frameCount, available - firstFrame) * bytesPerFrame);
}

std::optional<quint32> PcmDecoder::readWaveHeader()
{
    if (!output_.isOpen() && !output_.open(QIODevice::ReadOnly | QIODevice::Unbuffered))
        return std::nullopt;
    if (!output_.seek(0))
        return std::nullopt;
    const QByteArray riff = output_.read(12);
    if (!riff.startsWith("RIFF") || riff.mid(8) != "WAVE")
        return std::nullopt;

    // mpv versions write either a standard or an extensible fmt chunk.
    // Both put the data chunk immediately after it.
    const QByteArray format = output_.read(8);
    if (format.size() != 8 || !format.startsWith("fmt "))
        return std::nullopt;
    const quint32 formatSize = qFromLittleEndian<quint32>(format.constData() + 4);
    if (formatSize < 16 || formatSize > 40)
        return std::nullopt;
    const QByteArray fmt = output_.read(formatSize);
    if (fmt.size() != formatSize || qFromLittleEndian<quint16>(fmt.constData() + 2) != 2
        || qFromLittleEndian<quint32>(fmt.constData() + 4) != sampleRate
        || qFromLittleEndian<quint16>(fmt.constData() + 14) != 16)
        return std::nullopt;
    const QByteArray data = output_.read(8);
    if (data.size() != 8 || !data.startsWith("data"))
        return std::nullopt;
    dataOffset_ = output_.pos();
    return qFromLittleEndian<quint32>(data.constData() + 4);
}

void PcmDecoder::updateProgress()
{
    if (dataOffset_ == 0)
        readWaveHeader();
    const qint64 available = availableFrames();
    if (available > reportedFrames_) {
        reportedFrames_ = available;
        emit progressed(available);
    }
}

void PcmDecoder::mpvWakeup(void* ctx)
{
    auto* decoder = static_cast<PcmDecoder*>(ctx);
    QMetaObject::invokeMethod(decoder, &PcmDecoder::processMpvEvents, Qt::QueuedConnection);
}

void PcmDecoder::processMpvEvents()
{
    while (mpv_) {
        const mpv_event* event = mpv_wait_event(mpv_, 0);
        if (event->event_id == MPV_EVENT_NONE)
            return;
        if (event->event_id == MPV_EVENT_END_FILE) {
            const auto* end = static_cast<const mpv_event_end_file*>(event->data);
            if (end->reason == MPV_END_FILE_REASON_EOF)
                finish();
            else
                fail(end->error < 0 ? QString::fromUtf8(mpv_error_string(end->error))
                                    : QStringLiteral("Audio decode ended before EOF"));
            return;
        }
        if (event->event_id == MPV_EVENT_COMMAND_REPLY && event->error < 0) {
            fail(QString::fromUtf8(mpv_error_string(event->error)));
            return;
        }
        // No failure in itself: a damaged frame or a broken tag is an error
        // in the log too, and AudioPlayer plays on past it. What there is to
        // say if nothing comes out in the end (see finish()).
        if (event->event_id == MPV_EVENT_LOG_MESSAGE) {
            const auto* log = static_cast<const mpv_event_log_message*>(event->data);
            lastError_ = QString::fromUtf8(log->text).trimmed();
        }
        if (event->event_id == MPV_EVENT_QUEUE_OVERFLOW || event->event_id == MPV_EVENT_SHUTDOWN) {
            fail(QStringLiteral("Lost contact with the PCM decoder"));
            return;
        }
    }
}

void PcmDecoder::finish()
{
    destroyMpv(); // closes the writer even if the end event preceded the flush
    const auto dataSize = readWaveHeader();
    if (!dataSize || *dataSize == 0 || *dataSize % bytesPerFrame != 0 || *dataSize != output_.size() - dataOffset_) {
        fail(lastError_.isEmpty() ? QStringLiteral("Audio decode did not produce a complete PCM file") : lastError_);
        return;
    }
    totalFrames_ = *dataSize / bytesPerFrame;
    emit completed(*totalFrames_);
}

void PcmDecoder::fail(const QString& message)
{
    const QString reason = message; // cancel() clears lastError_
    cancel();
    emit failed(reason);
}

} // namespace Playback
