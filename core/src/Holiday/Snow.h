#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

#include "Snowfall.h"

namespace Holiday {

// The snow on the playing track's cover, for both fronts: when it falls, its
// clock and what it asks of the music. A view tells what it shows, draws
// snowfall() on every changed(), and holds the music's pulse, passing its
// beats to beat(), while wantsBeats(). Out of season nothing of it runs.
class Snow : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool allowed READ allowed WRITE setAllowed NOTIFY stateChanged)
    Q_PROPERTY(bool shown READ shown WRITE setShown NOTIFY stateChanged)
    Q_PROPERTY(bool playing READ playing WRITE setPlaying NOTIFY stateChanged)
    Q_PROPERTY(QString track READ track WRITE setTrack NOTIFY stateChanged)
    Q_PROPERTY(bool wantsBeats READ wantsBeats NOTIFY wantsBeatsChanged)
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
    static bool inSeason();
    const Snowfall& snowfall() const { return snowfall_; }
    bool isRunning() const { return timer_.isActive(); }

public slots:
    void beat(float strength);

signals:
    void changed();
    void stateChanged();
    void wantsBeatsChanged(bool wants);

private:
    void update();
    void advance();

    Snowfall snowfall_;
    QTimer timer_;
    QElapsedTimer clock_;
    bool allowed_ = false;
    bool shown_ = false;
    bool playing_ = false;
    bool wantsBeats_ = false;
    QString track_;
};

} // namespace Holiday
