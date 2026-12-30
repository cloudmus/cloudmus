#pragma once

#include <QColor>
#include <QList>
#include <QPointF>
#include <QRandomGenerator>
#include <QRectF>
#include <QSizeF>

#include <optional>

namespace Holiday {

// The drift's color, from its top down.
inline constexpr QColor kSnowTop { 255, 255, 255 };
inline constexpr QColor kSnowBottom { 232, 241, 250 };

// Snow falling behind a cover, landing on its top edge and lying there as a
// drift: where everything is, with no drawing and no clock of its own (Snow has
// that one). In the view's logical pixels; the drift and the flakes are sized
// by the cover, so that it looks the same large and small.
class Snowfall {
public:
    enum class Mode {
        Off, // no snow at all; the drift is forgotten
        Falling,
        Resting, // the last flakes fade away, the drift lies
        Still // saving power: only a drift that never moves
    };

    // A soft round piece of snow, `opacity` 0..1: solid to kSolid of its radius,
    // fading out by kSoft of it.
    struct Flake {
        QPointF center;
        qreal radius = 0;
        qreal opacity = 0;
    };
    static constexpr qreal kSolid = 0.35;
    static constexpr qreal kSoft = 1.25;
    // The drift across the cover, left to right: solid from `top` to `edge`,
    // then dissolving down to `bottom`.
    struct Column {
        qreal x = 0;
        qreal top = 0;
        qreal edge = 0;
        qreal bottom = 0;
    };

    // Where its height tends, of the cover's side. It doesn't get there while
    // snow falls: past kShedShare of it a piece slides off, leaving some.
    static constexpr qreal kDriftShare = 0.16;
    static constexpr qreal kShedShare = 0.6;
    // How long it would take to nearly get there.
    static constexpr qreal kGrowMs = 180000;

    explicit Snowfall(quint32 seed = QRandomGenerator::global()->generate());

    // `cover`: empty for none. `headroom`: how far over it the drift may rise;
    // what doesn't fit lies lower, over the cover.
    void setScene(const QSizeF& size, const QRectF& cover, qreal headroom);
    void setMode(Mode mode);
    Mode mode() const { return mode_; }

    void step(qreal dtMs);
    // A beat of the music, 0..1: the falling snow sways with it. The drift lies.
    void beat(float strength);
    // The drift slides down, giving way first at `x`; unset: anywhere.
    void collapse(std::optional<qreal> x = std::nullopt);
    // A piece of it at its highest place does, a thin layer staying there.
    void shed();

    // On the drift, or as near as `slop` over it.
    bool hitsDrift(const QPointF& point, qreal slop = 0) const;
    // Nothing moves and nothing will until something happens.
    bool isSettled() const;
    // 0..1 of its full height, where it's highest.
    qreal driftHeight() const;

    // Behind the cover...
    QList<Flake> falling() const;
    // ...and in front of it, in this order: the drift, the loose snow on its
    // top with the flakes that have just landed, and what slides down.
    QList<Column> drift() const;
    QList<Flake> powder() const;
    QList<Flake> avalanche() const;

private:
    // The drift is worked out on a cover this wide, then scaled to the real one.
    static constexpr qreal kSide = 240;
    static constexpr int kColumns = 121;

    struct Falling {
        QPointF at; // shares of the scene, so that a resize keeps them spread out
        qreal depth = 0; // 0 far .. 1 near: larger and faster
        qreal phase = 0;
        bool lands = false; // on the drift, rather than passing behind the cover
    };
    // These three on the cover of kSide, down from its top edge.
    struct Grain {
        qreal x = 0;
        qreal depth = 0;
        qreal radius = 0;
    };
    struct Landed {
        qreal x = 0;
        qreal radius = 0;
        qreal ageMs = 0;
    };
    struct Chunk {
        QPointF at;
        QPointF velocity; // per second
        qreal gravity = 0;
        qreal radius = 0;
        qreal ageMs = 0;
        qreal lifeMs = 0;
    };

    qreal random(qreal from, qreal to);
    qreal scale() const { return cover_.width() / kSide; }
    qreal flakeScale() const;
    static qreal columnX(int column);
    static int columnAt(qreal x);
    qreal highest() const;
    // How much of the drift's height goes over the cover.
    qreal risen() const;
    void reshape();
    void clearMotion();
    void respawn(Falling& flake, bool anywhere);
    void stepFlakes(qreal dtMs);
    void stepDrift(qreal dtMs);
    void stepSlide(qreal dtMs);
    void slideFrom(qreal x);
    void land(qreal x, qreal radius);

    QRandomGenerator random_;
    Mode mode_ = Mode::Off;
    QSizeF size_;
    QRectF cover_;
    qreal headroom_ = 0;
    QList<Falling> flakes_;
    qreal presence_ = 0; // the flakes' opacity, 0..1
    qreal timeMs_ = 0;
    qreal gust_ = 0; // after a beat, 0..1
    QList<qreal> heights_; // of each column
    QList<qreal> shape_; // each column's share of the height
    QList<qreal> hem_; // and how far its lower edge reaches
    QList<Grain> grains_;
    QList<Landed> landed_;
    QList<Chunk> chunks_;
    // An avalanche going on: whether of all the drift, for how long, when each
    // column goes, which have, and the height each is left with.
    bool sliding_ = false;
    bool whole_ = false;
    qreal slideMs_ = 0;
    QList<qreal> slideAtMs_;
    QList<bool> gone_;
    QList<qreal> left_;
    qreal nextShedMs_ = 0; // not before, of timeMs_
};

} // namespace Holiday
