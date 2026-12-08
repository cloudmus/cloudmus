#pragma once

#include <QList>
#include <QObject>

namespace Power {

// Only long-running animations use the ambient rate: short transitions
// stay at full frame rate so interactions still feel immediate, and so do
// About, the welcome and the introduction, which are never left on for long.
class PowerSaver : public QObject {
    Q_OBJECT
    Q_PROPERTY(QList<int> fpsChoices READ fpsPresets CONSTANT)
    Q_PROPERTY(Mode mode READ mode WRITE setMode NOTIFY changed)
    Q_PROPERTY(int fps READ fps WRITE setFps NOTIFY changed)
    Q_PROPERTY(bool systemSaving READ systemSaving WRITE setSystemSaving NOTIFY changed)
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(int ambientIntervalMs READ ambientIntervalMs NOTIFY changed)

public:
    enum class Mode {
        Off,
        On,
        Auto
    };
    Q_ENUM(Mode)

    explicit PowerSaver(QObject* parent = nullptr);
    static PowerSaver& instance();
    // The rates Settings offers; setFps() takes any in kMinFps..kMaxFps.
    static QList<int> fpsChoices();
    QList<int> fpsPresets() const { return fpsChoices(); }
    static constexpr int kMinFps = 1;
    static constexpr int kMaxFps = 1000;

    Mode mode() const { return mode_; }
    void setMode(Mode mode);
    int fps() const { return fps_; }
    void setFps(int fps);
    bool systemSaving() const { return systemSaving_; }
    void setSystemSaving(bool saving);
    bool active() const { return mode_ == Mode::On || (mode_ == Mode::Auto && systemSaving_); }
    // Zero lets the view follow the display's full frame rate.
    int ambientIntervalMs() const;

signals:
    void changed();

private:
    Mode mode_ = Mode::Auto;
    int fps_ = 5;
    bool systemSaving_ = false;
};

} // namespace Power
