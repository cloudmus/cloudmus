#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

namespace Power {

// One timer keeps consumers in phase so rendering can sleep between beats.
// It stops when saving is off or no consumer holds it.
class AmbientClock : public QObject {
    Q_OBJECT

public:
    explicit AmbientClock(QObject* parent = nullptr);
    static AmbientClock& instance();
    Q_INVOKABLE void acquire();
    Q_INVOKABLE void release();
    Q_INVOKABLE double nowMs() const { return clock_.nsecsElapsed() / 1000000.0; }
    bool isRunning() const { return timer_.isActive(); }

signals:
    void tick(double nowMs);

private:
    void sync();

    QTimer timer_;
    QElapsedTimer clock_;
    int holders_ = 0;
};

} // namespace Power
