#pragma once

#include <QColor>
#include <QList>
#include <QPointF>
#include <QRandomGenerator>
#include <QRectF>
#include <QSizeF>

namespace Holiday {

// The drift's color, from its top down.
inline constexpr QColor kSnowTop { 255, 255, 255 };
inline constexpr QColor kSnowBottom { 214, 228, 243 };

// Snow falling behind a cover and the drift that grows on its top edge: where
// everything is, with no drawing and no clock of its own (Snow has that one).
// Sizes are in the view's logical pixels.
class Snowfall {
public:
    enum class Mode {
        Off, // no snow at all; the drift is forgotten
        Falling,
        Resting, // the last flakes fade away, the drift lies
        Still // saving power: only a drift that never moves
    };

    // A round piece of snow, `opacity` 0..1.
    struct Flake {
        QPointF center;
        qreal radius = 0;
        qreal opacity = 0;
    };
    // The drift across the cover, left to right: its top and bottom at `x`.
    struct Column {
        qreal x = 0;
        qreal top = 0;
        qreal bottom = 0;
    };

    // The drift's height at the most, of the cover's side, and how long that takes.
    static constexpr qreal kDriftShare = 0.12;
    static constexpr qreal kGrowMs = 180000;
    // A beat this strong always tosses the drift up...
    static constexpr float kStrongBeat = 0.6f;
    // ...and any that was heard does (Playback::BeatDetector gives those it
    // only guessed less) once the drift has lain this long: in much of dance
    // music none is stronger.
    static constexpr float kHeardBeat = 0.25f;
    static constexpr qreal kHopRestMs = 4000;

    explicit Snowfall(quint32 seed = QRandomGenerator::global()->generate());

    // `cover`: empty for none. `headroom`: how far over it the drift may rise;
    // what doesn't fit hangs down over the cover's edge.
    void setScene(const QSizeF& size, const QRectF& cover, qreal headroom);
    void setMode(Mode mode);
    Mode mode() const { return mode_; }

    void step(qreal dtMs);
    // A beat of the music, which may toss the drift up.
    void kick(float strength);
    // The drift comes down as an avalanche.
    void collapse();

    // On the drift, or as near as `slop` over it.
    bool hitsDrift(const QPointF& point, qreal slop = 0) const;
    // Nothing moves and nothing will until something happens.
    bool isSettled() const;
    // 0..1 of its full height.
    qreal driftHeight() const;

    // Behind the cover, and in front of it.
    QList<Flake> falling() const;
    QList<Column> drift() const;
    QList<Flake> avalanche() const;

private:
    struct Falling {
        // Shares of the scene, so that a resize keeps them spread out.
        qreal x = 0;
        qreal y = 0;
        qreal depth = 0; // 0 far .. 1 near: larger and faster
        qreal phase = 0;
    };
    struct Chunk {
        QPointF at;
        QPointF velocity; // px/s
        qreal radius = 0;
        qreal ageMs = 0;
    };

    qreal random(qreal from, qreal to);
    void reshape();
    void fillFlakes();
    void throwChunk(const Column& from, qreal up);

    QRandomGenerator random_;
    Mode mode_ = Mode::Off;
    QSizeF size_;
    QRectF cover_;
    qreal headroom_ = 0;
    QList<Falling> flakes_;
    qreal presence_ = 0; // the flakes' opacity, 0..1
    qreal timeMs_ = 0;
    qreal grown_ = 0; // of kGrowMs, 0..1
    QList<qreal> bumps_; // the drift's shape: each column's share of the height
    QList<qreal> icing_; // and how far it hangs over the edge
    qreal hop_ = 0; // px over the cover
    qreal hopVelocity_ = 0;
    qreal hoppedMs_ = -kHopRestMs; // when it last did, of timeMs_
    QList<Chunk> chunks_;
};

} // namespace Holiday
