#pragma once

#include <QByteArray>
#include <QFile>
#include <QObject>
#include <QTemporaryDir>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>

struct mpv_handle;

namespace Playback {

class StreamDownload;
class StreamRelay;

// A separate, untimed mpv decodes into a file. All methods and signals are
// on the owning thread. A frame is one sample per channel (four bytes).
class PcmDecoder : public QObject {
    Q_OBJECT

public:
    static constexpr int sampleRate = 48000;
    static constexpr int bytesPerFrame = 4;

    // Each decode keeps a private temporary directory under scratchDirectory.
    explicit PcmDecoder(const QString& scratchDirectory, QObject* parent = nullptr);
    ~PcmDecoder() override;

    // Starting again discards the previous decode. Keep download alive
    // until decoding finishes or is cancelled.
    void decodeFile(const QString& path);
    // AudioPlayer input, including its private loopback relay.
    void decodeInput(const QString& input);
    void decodeDownload(StreamDownload* download);
    void cancel();
#ifdef Q_OS_ANDROID
    void setContentOpener(std::function<int(const QString&)> opener) { contentOpener_ = std::move(opener); }
#endif

    qint64 availableFrames() const;
    // Exact count at EOF, including mpv's codec-specific delay/padding
    // handling. Container duration alone cannot give this count.
    std::optional<qint64> totalFrames() const { return totalFrames_; }

    // Up to frameCount already available frames. PCM is signed 16-bit
    // little-endian stereo, before player volume, fades and device DSP.
    // Index / sampleRate is track time for continuous audio starting at
    // zero in mpv's rebased timeline. A track with a leading offset
    // relative to the container's start, or timestamp gaps, needs a
    // timestamp map: mpv's PCM output concatenates samples in those cases.
    QByteArray readFrames(qint64 firstFrame, qint64 frameCount);

signals:
    // While decoding. completed() also reports the final available count.
    void progressed(qint64 availableFrames);
    void completed(qint64 totalFrames);
    void failed(QString message);

private:
    static void mpvWakeup(void* ctx);
    void processMpvEvents();
    void start(const QString& input);
    void destroyMpv();
    void updateProgress();
    std::optional<quint32> readWaveHeader();
    void finish();
    void fail(const QString& message);

#ifdef Q_OS_ANDROID
    std::function<int(const QString&)> contentOpener_;
#endif
    QString scratchDirectory_;
    std::unique_ptr<QTemporaryDir> outputDirectory_;
    QFile output_;
    qint64 dataOffset_ = 0;
    qint64 reportedFrames_ = 0;
    std::optional<qint64> totalFrames_;
    QString lastError_; // the last one in mpv's log
    mpv_handle* mpv_ = nullptr;
    QTimer progressTimer_;
    std::unique_ptr<StreamRelay> relay_;
    QMetaObject::Connection abandonedConnection_;
    QMetaObject::Connection destroyedConnection_;
};

} // namespace Playback
