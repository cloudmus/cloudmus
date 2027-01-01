#pragma once

#include <QElapsedTimer>
#include <QObject>

#include "Snowfall.h"

namespace Holiday {

// The snow on the playing track's cover, for both fronts: when it falls and
// what it asks of the display and the music. A view tells what it shows, draws
// snowfall() on every changed(), and holds the music's pulse, passing its
// beats to beat(), while wantsBeats(). While running() it calls frame() on every
// frame of the display. Out of season nothing of it runs, and while saving power
// (Power::PowerSaver) the drift only lies there.
class Snow : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool allowed READ allowed WRITE setAllowed NOTIFY stateChanged)
    Q_PROPERTY(bool shown READ shown WRITE setShown NOTIFY stateChanged)
    Q_PROPERTY(bool playing READ playing WRITE setPlaying NOTIFY stateChanged)
    Q_PROPERTY(QString track READ track WRITE setTrack NOTIFY stateChanged)
    Q_PROPERTY(bool wantsBeats READ wantsBeats NOTIFY wantsBeatsChanged)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(bool inSeason READ inSeason CONSTANT)

public:
    explicit Snow(QObject* parent = nullptr);

    // The user's setting.
    bool allowed() const { return allowed_; }
    void setAllowed(bool allowed);
    // Whether the view is on screen.
    bool shown() const { return shown_; }
    void setShown(bool shown);
    bool playing() const { return playing_; }
    void setPlaying(bool playing);
    // Whatever tells one track from another; empty: none. A change brings the
    // drift down.
    QString track() const { return track_; }
    void setTrack(const QString& track);

    Q_INVOKABLE void setScene(const QSizeF& size, const QRectF& cover, qreal headroom);
    Q_INVOKABLE bool hitsDrift(const QPointF& point, qreal slop) const { return snowfall_.hitsDrift(point, slop); }
    Q_INVOKABLE void collapse();
    // From where it was touched.
    Q_INVOKABLE void collapseAt(const QPointF& point);

    bool wantsBeats() const { return wantsBeats_; }
    // Something of it moves, and it's seen.
    bool running() const { return running_; }
    static bool inSeason();
    const Snowfall& snowfall() const { return snowfall_; }

public slots:
    void beat(float strength);
    // To now, whenever that is.
    void frame();

signals:
    void changed();
    void stateChanged();
    void wantsBeatsChanged(bool wants);
    void runningChanged(bool running);

private:
    void update();
    void setRunning(bool running);

    Snowfall snowfall_;
    QElapsedTimer clock_;
    bool allowed_ = false;
    bool shown_ = false;
    bool playing_ = false;
    bool wantsBeats_ = false;
    bool running_ = false;
    QString track_;
};

} // namespace Holiday
