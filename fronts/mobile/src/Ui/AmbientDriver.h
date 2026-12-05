#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

namespace Ui {

// One phase for every ambient animation and sampled progress value in the UI.
// Subscribers share the deadline; joining never restarts an active timer.
class AmbientDriver : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool saving READ saving WRITE setSaving NOTIFY savingChanged)
    Q_PROPERTY(int fps READ fps WRITE setFps NOTIFY fpsChanged)
public:
    explicit AmbientDriver(QObject* parent = nullptr) : QObject(parent)
    {
        clock_.start();
        timer_.setTimerType(Qt::PreciseTimer);
        timer_.setInterval(200);
        connect(&timer_, &QTimer::timeout, this, [this]() { emit tick(nowMs()); });
    }
    bool saving() const { return saving_; }
    int fps() const { return fps_; }
    void setSaving(bool saving)
    {
        if (saving_ == saving)
            return;
        saving_ = saving;
        updateTimer();
        emit savingChanged();
    }
    void setFps(int fps)
    {
        // Any whole rate; at least one frame a second keeps the interval finite.
        fps = qBound(1, fps, 1000);
        if (fps_ == fps)
            return;
        fps_ = fps;
        timer_.setInterval(qRound(1000.0 / fps_));
        emit fpsChanged();
    }
    Q_INVOKABLE double nowMs() const { return clock_.nsecsElapsed() / 1000000.0; }
    Q_INVOKABLE void acquire() { ++subscribers_; updateTimer(); }
    Q_INVOKABLE void release()
    {
        if (subscribers_ > 0)
            --subscribers_;
        updateTimer();
    }
signals:
    void savingChanged();
    void fpsChanged();
    void tick(double nowMs);
private:
    void updateTimer()
    {
        if (saving_ && subscribers_ > 0) {
            if (!timer_.isActive())
                timer_.start();
        } else {
            timer_.stop();
        }
    }
    QElapsedTimer clock_;
    QTimer timer_;
    bool saving_ = false;
    int fps_ = 5;
    int subscribers_ = 0;
};

} // namespace Ui
