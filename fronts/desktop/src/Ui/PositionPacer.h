#pragma once

#include <QObject>

#include "FrameClock.h"

namespace Ui {

// Samples the latest playback report on the common ambient beat while
// saving power. User actions and state changes bypass the sampling delay.
class PositionPacer : public QObject {
    Q_OBJECT
public:
    explicit PositionPacer(QObject* parent = nullptr);
    void setPosition(qint64 positionMs, qint64 durationMs);
    void setBuffered(qint64 bufferedMs);
    void setPlaying(bool playing);
    void resetTrack(qint64 durationMs);
    void seek(qint64 positionMs);
signals:
    void positionReady(qint64 positionMs, qint64 durationMs, qint64 bufferedMs);

private:
    void schedule();
    void flush();
    void onFrame();
    bool dirty_ = false;
    bool playing_ = false;
    AmbientTicker ticker_;
    qint64 positionMs_ = 0;
    qint64 durationMs_ = 0;
    qint64 bufferedMs_ = -1;
};

} // namespace Ui
