#pragma once

#include <QObject>

namespace Power {

// The playback position as the views show it. Seeks, track changes and
// play/pause show at once; ordinary reports wait for the ambient beat while
// saving power, and otherwise pass straight through.
class PlaybackSampler : public QObject {
    Q_OBJECT
    // Off while nobody looks: reports are kept, and shown once it's on again.
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled)
    // Estimates the position between reports, for a view that gets them less
    // often than it draws (the mobile front's, from another process).
    Q_PROPERTY(bool extrapolating READ extrapolating WRITE setExtrapolating)
    Q_PROPERTY(qint64 positionMs READ positionMs NOTIFY positionReady)
    Q_PROPERTY(qint64 durationMs READ durationMs NOTIFY positionReady)
    Q_PROPERTY(qint64 bufferedMs READ bufferedMs NOTIFY positionReady)

public:
    explicit PlaybackSampler(QObject* parent = nullptr);
    ~PlaybackSampler() override;

    bool enabled() const { return enabled_; }
    void setEnabled(bool enabled);
    bool extrapolating() const { return extrapolating_; }
    void setExtrapolating(bool extrapolating) { extrapolating_ = extrapolating; }
    qint64 positionMs() const { return shownPosition_; }
    qint64 durationMs() const { return shownDuration_; }
    qint64 bufferedMs() const { return shownBuffered_; }

    Q_INVOKABLE void setPosition(qint64 positionMs, qint64 durationMs);
    Q_INVOKABLE void setDuration(qint64 durationMs);
    Q_INVOKABLE void setBuffered(qint64 bufferedMs);
    Q_INVOKABLE void setPlaying(bool playing);
    Q_INVOKABLE void seek(qint64 positionMs);
    // Everything anew, with no state in between seen.
    Q_INVOKABLE void reset(qint64 positionMs, qint64 durationMs, qint64 bufferedMs, bool playing);
    void resetTrack(qint64 durationMs) { reset(0, durationMs, -1, playing_); }
    // Shows what's due: on the ambient beat by itself, and on the display's
    // frames by a view that extrapolates.
    Q_INVOKABLE void frame();

signals:
    void positionReady(qint64 positionMs, qint64 durationMs, qint64 bufferedMs);
    // Shown out of turn, so that what's sampled beside the position follows.
    void resetApplied();

private:
    void moveTo(qint64 positionMs);
    void schedule();
    void flush();
    void sync();

    bool enabled_ = true;
    bool extrapolating_ = false;
    bool playing_ = false;
    bool seekPending_ = false;
    bool dirty_ = false;
    bool held_ = false; // the ambient clock
    double reportedAt_ = 0;
    qint64 position_ = 0;
    qint64 duration_ = 0;
    qint64 buffered_ = -1;
    qint64 shownPosition_ = 0;
    qint64 shownDuration_ = 0;
    qint64 shownBuffered_ = -1;
};

} // namespace Power
