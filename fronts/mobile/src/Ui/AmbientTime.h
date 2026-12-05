#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QtQml/qqmlregistration.h>

namespace Ui {

// A monotonic time source shared by both of AmbientClock's drivers.
class AmbientTime : public QObject {
    Q_OBJECT
    QML_ELEMENT
public:
    explicit AmbientTime(QObject* parent = nullptr) : QObject(parent) { clock_.start(); }
    Q_INVOKABLE double nowMs() const { return clock_.nsecsElapsed() / 1000000.0; }
private:
    QElapsedTimer clock_;
};

} // namespace Ui
