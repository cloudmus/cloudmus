#pragma once

#include <QByteArray>
#include <QString>
#include <QTemporaryFile>

#include <memory>
#include <optional>

#include "SoundTimeline.h"

struct mpv_handle;

namespace Playback {

// A quiet second sound next to the music: to the same output and at the same
// time, without the music's own chain knowing of it. It starts as silence as
// long as the track, and what is to be heard is written ahead of the playing.
// Stereo, 48 kHz, 16 bits. AudioPlayer::sideStream() makes one.
class SideStream {
public:
    SideStream(const QByteArray& output, const QByteArray& device);
    ~SideStream();
    SideStream(const SideStream&) = delete;
    SideStream& operator=(const SideStream&) = delete;

    // Plays on from there once it's loaded.
    bool open(qint64 frames, double fromSeconds);
    void close();
    bool isOpen() const { return bool(file_); }
    // Some seconds ahead of what plays: mpv reads in advance.
    void write(qint64 firstFrame, const QByteArray& sound);
    void seek(double seconds);
    void setPaused(bool paused);
    void setVolume(double percent);
    // What is heard now, none while it isn't playing.
    std::optional<AudiblePosition> position();

private:
    mpv_handle* mpv_ = nullptr;
    std::unique_ptr<QTemporaryFile> file_;
    bool paused_ = false;
    std::optional<double> volume_;
};

} // namespace Playback
