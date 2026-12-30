#include "SideStream.h"

#include <QDir>
#include <QLoggingCategory>

#include <mpv/client.h>

#include <algorithm>
#include <cmath>
#include <utility>

#include "WaveFile.h"

Q_LOGGING_CATEGORY(lcSideStream, "cloudmus.sidestream")

namespace Playback {

namespace {
// The most a WAV file holds.
constexpr qint64 kMostFrames = 1'000'000'000;
} // namespace

SideStream::SideStream(const QByteArray& output, const QByteArray& device)
{
    mpv_ = mpv_create();
    if (!mpv_)
        return;
    if (!output.isEmpty())
        mpv_set_option_string(mpv_, "ao", output.constData());
    if (!device.isEmpty())
        mpv_set_option_string(mpv_, "audio-device", device.constData());
    mpv_set_option_string(mpv_, "vid", "no");
    mpv_set_option_string(mpv_, "keep-open", "always");
    mpv_set_option_string(mpv_, "volume-max", "130");
    mpv_set_option_string(mpv_, "audio-client-name", "CloudMus");
    mpv_set_option_string(mpv_, "force-media-title", "CloudMus");
    if (mpv_initialize(mpv_) < 0) {
        qCWarning(lcSideStream) << "mpv_initialize failed";
        mpv_terminate_destroy(std::exchange(mpv_, nullptr));
    }
}

SideStream::~SideStream()
{
    if (mpv_)
        mpv_terminate_destroy(mpv_);
}

bool SideStream::open(qint64 frames, double fromSeconds)
{
    close();
    if (!mpv_ || frames <= 0 || frames >= kMostFrames)
        return false;
    auto file = std::make_unique<QTemporaryFile>(QDir::tempPath() + QStringLiteral("/cloudmus-side-XXXXXX.wav"));
    const qint64 bytes = frames * 4;
    if (!file->open() || file->write(waveHeader(2, quint32(bytes))) != waveHeaderBytes
        || !file->resize(waveHeaderBytes + bytes) || !file->flush()) {
        qCWarning(lcSideStream) << "no file for the sound:" << file->errorString();
        return false;
    }
    file_ = std::move(file);
    setPaused(paused_);
    const auto start = QByteArray::number(std::max(0.0, fromSeconds), 'f', 4);
    mpv_set_property_string(mpv_, "start", start.constData());
    const auto path = file_->fileName().toUtf8();
    const char* load[] = { "loadfile", path.constData(), nullptr };
    if (mpv_command(mpv_, load) < 0) {
        file_.reset();
        return false;
    }
    return true;
}

void SideStream::close()
{
    if (!file_)
        return;
    const char* stop[] = { "stop", nullptr };
    mpv_command(mpv_, stop);
    file_.reset();
}

void SideStream::write(qint64 firstFrame, const QByteArray& sound)
{
    if (!file_)
        return;
    if (!file_->seek(waveHeaderBytes + firstFrame * 4) || file_->write(sound) != sound.size() || !file_->flush())
        qCWarning(lcSideStream) << "couldn't write the sound:" << file_->errorString();
}

void SideStream::seek(double seconds)
{
    if (!file_)
        return;
    const auto to = QByteArray::number(std::max(0.0, seconds), 'f', 4);
    const char* seek[] = { "seek", to.constData(), "absolute+exact", nullptr };
    mpv_command(mpv_, seek);
}

void SideStream::setPaused(bool paused)
{
    paused_ = paused;
    if (mpv_)
        mpv_set_property_string(mpv_, "pause", paused ? "yes" : "no");
}

void SideStream::setVolume(double percent)
{
    if (!mpv_ || volume_ == percent)
        return;
    volume_ = percent;
    mpv_set_property(mpv_, "volume", MPV_FORMAT_DOUBLE, &percent);
}

std::optional<AudiblePosition> SideStream::position()
{
    if (!file_ || paused_)
        return std::nullopt;
    // Nobody waits for its events, so that their queue doesn't fill up.
    while (mpv_wait_event(mpv_, 0)->event_id != MPV_EVENT_NONE) { }
    double position = 0;
    const auto before = AudiblePosition::Clock::now();
    if (mpv_get_property(mpv_, "audio-pts", MPV_FORMAT_DOUBLE, &position) < 0 || !std::isfinite(position))
        return std::nullopt;
    const auto after = AudiblePosition::Clock::now();
    return AudiblePosition { position, before + (after - before) / 2 };
}

} // namespace Playback
