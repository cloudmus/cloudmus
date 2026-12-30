#include "Snowfall.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace Holiday {

namespace {
constexpr qreal kPi = std::numbers::pi;
constexpr int kColumns = 48;
// One flake for this much of the scene, px².
constexpr qreal kAreaPerFlake = 5500;
constexpr int kMaxFlakes = 90;
constexpr qreal kPresenceMs = 2500;
constexpr qreal kFarSpeed = 16; // px/s
constexpr qreal kNearSpeed = 52;
constexpr qreal kSway = 9; // px
constexpr qreal kGravity = 900; // px/s²
constexpr qreal kChunkMs = 1500;
constexpr int kMaxChunks = 160;
// The drift that lies there while power is saved.
constexpr qreal kStillGrown = 0.4;
// Lower than this there's nothing to see or to hit, px.
constexpr qreal kLeastDrift = 2;
}

Snowfall::Snowfall(quint32 seed)
    : random_(seed)
{
    reshape();
}

qreal Snowfall::random(qreal from, qreal to) { return from + (to - from) * random_.generateDouble(); }

void Snowfall::reshape()
{
    // A few waves, no two drifts alike, rounded off at the cover's corners.
    const qreal first = random(0, 2 * kPi);
    const qreal second = random(0, 2 * kPi);
    const qreal third = random(0, 2 * kPi);
    bumps_.clear();
    icing_.clear();
    for (int i = 0; i < kColumns; ++i) {
        const qreal at = qreal(i) / (kColumns - 1);
        const qreal ends = std::pow(std::sin(kPi * at), 0.45);
        const qreal waves = 0.76 + 0.15 * std::sin(at * 7 + first) + 0.09 * std::sin(at * 17 + second);
        bumps_.append(ends * waves);
        icing_.append(ends * (0.55 + 0.45 * std::sin(at * 23 + third)));
    }
}

void Snowfall::setScene(const QSizeF& size, const QRectF& cover, qreal headroom)
{
    size_ = size;
    cover_ = cover;
    headroom_ = std::max<qreal>(0, headroom);
    fillFlakes();
}

void Snowfall::fillFlakes()
{
    const qsizetype wanted = std::min<qsizetype>(kMaxFlakes, qsizetype(size_.width() * size_.height() / kAreaPerFlake));
    while (flakes_.size() > wanted)
        flakes_.removeLast();
    while (flakes_.size() < wanted)
        flakes_.append(Falling { random(0, 1), random(0, 1), random(0, 1), random(0, 2 * kPi) });
}

void Snowfall::setMode(Mode mode)
{
    if (mode == mode_)
        return;
    mode_ = mode;
    if (mode == Mode::Off)
        grown_ = 0;
    if (mode == Mode::Still)
        grown_ = std::max(grown_, kStillGrown);
    if (mode == Mode::Off || mode == Mode::Still) {
        presence_ = 0;
        hop_ = 0;
        hopVelocity_ = 0;
        chunks_.clear();
    }
}

void Snowfall::step(qreal dtMs)
{
    if (mode_ == Mode::Off || mode_ == Mode::Still)
        return;
    const qreal dt = dtMs / 1000;
    const bool falling = mode_ == Mode::Falling;
    timeMs_ += dtMs;
    presence_ = std::clamp(presence_ + (falling ? dtMs : -dtMs) / kPresenceMs, 0.0, 1.0);
    if (falling && !cover_.isEmpty())
        grown_ = std::min(1.0, grown_ + dtMs / kGrowMs);

    if (size_.height() > 0) {
        for (Falling& flake : flakes_) {
            flake.y += (kFarSpeed + (kNearSpeed - kFarSpeed) * flake.depth) * dt / size_.height();
            if (flake.y > 1.02) {
                flake.y = -0.02;
                flake.x = random(0, 1);
            }
        }
    }

    if (hop_ > 0 || hopVelocity_ > 0) {
        hopVelocity_ -= kGravity * dt;
        hop_ += hopVelocity_ * dt;
        if (hop_ <= 0) {
            hop_ = 0;
            hopVelocity_ = 0;
        }
    }

    for (Chunk& chunk : chunks_) {
        chunk.velocity.ry() += kGravity * dt;
        chunk.at += chunk.velocity * dt;
        chunk.ageMs += dtMs;
    }
    chunks_.removeIf(
        [this](const Chunk& chunk) { return chunk.ageMs >= kChunkMs || chunk.at.y() - chunk.radius > size_.height(); });
}

void Snowfall::throwChunk(const Column& from, qreal up)
{
    if (chunks_.size() >= kMaxChunks)
        return;
    chunks_.append(Chunk { QPointF(from.x, random(from.top, from.bottom)),
        QPointF(random(-45, 45), random(-up, up * 0.2)), random(1.5, 5) });
}

void Snowfall::kick(float strength)
{
    if (mode_ != Mode::Falling || hop_ > 0)
        return;
    const bool rested = timeMs_ - hoppedMs_ >= kHopRestMs;
    if (strength < (rested ? kHeardBeat : kStrongBeat))
        return;
    const QList<Column> columns = drift();
    if (columns.isEmpty())
        return;
    // Up by a few pixels, higher for a stronger beat and a larger cover.
    const qreal height = cover_.width() * (0.015 + 0.02 * strength);
    hoppedMs_ = timeMs_;
    hopVelocity_ = std::sqrt(2 * kGravity * height);
    for (int i = 0; i < 4; ++i)
        throwChunk(columns.at(random_.bounded(int(columns.size()))), 140);
}

void Snowfall::collapse()
{
    if (mode_ == Mode::Off || mode_ == Mode::Still)
        return;
    const QList<Column> columns = drift();
    // As much snow as there was.
    const int perColumn = 1 + int(driftHeight() * 2.99);
    for (const Column& column : columns) {
        for (int i = 0; i < perColumn; ++i)
            throwChunk(column, 90);
    }
    grown_ = 0;
    hop_ = 0;
    hopVelocity_ = 0;
    reshape();
}

qreal Snowfall::driftHeight() const
{
    // Quick at first, so that it's there to notice early in a track.
    return 1 - (1 - grown_) * (1 - grown_);
}

QList<Snowfall::Flake> Snowfall::falling() const
{
    QList<Flake> flakes;
    if (presence_ <= 0)
        return flakes;
    flakes.reserve(flakes_.size());
    for (const Falling& flake : flakes_) {
        const qreal sway = std::sin(timeMs_ / 1400 + flake.phase) * kSway * (0.4 + flake.depth);
        flakes.append(Flake { QPointF(flake.x * size_.width() + sway, flake.y * size_.height()),
            1.1 + 2.3 * flake.depth, presence_ * (0.3 + 0.5 * flake.depth) });
    }
    return flakes;
}

QList<Snowfall::Column> Snowfall::drift() const
{
    QList<Column> columns;
    const qreal tallest = cover_.width() * kDriftShare * driftHeight();
    if (mode_ == Mode::Off || cover_.isEmpty() || tallest < kLeastDrift)
        return columns;
    const qreal rise = std::min(tallest, headroom_);
    // What hangs over the edge: a little always, for it not to look cut off.
    const qreal hang = tallest * 0.18 + (tallest - rise);
    const qreal inset = cover_.width() * 0.015;
    columns.reserve(kColumns);
    for (int i = 0; i < kColumns; ++i) {
        const qreal x = cover_.left() + inset + (cover_.width() - 2 * inset) * i / (kColumns - 1);
        columns.append(
            Column { x, cover_.top() - rise * bumps_.at(i) - hop_, cover_.top() + hang * icing_.at(i) - hop_ });
    }
    return columns;
}

QList<Snowfall::Flake> Snowfall::avalanche() const
{
    QList<Flake> flakes;
    flakes.reserve(chunks_.size());
    for (const Chunk& chunk : chunks_)
        flakes.append(Flake { chunk.at, chunk.radius, 1 - chunk.ageMs / kChunkMs });
    return flakes;
}

bool Snowfall::hitsDrift(const QPointF& point, qreal slop) const
{
    const QList<Column> columns = drift();
    if (columns.isEmpty() || point.x() < columns.first().x || point.x() > columns.last().x)
        return false;
    const qreal width = columns.last().x - columns.first().x;
    const Column& column = columns.at(qRound((point.x() - columns.first().x) / width * (columns.size() - 1)));
    return point.y() >= column.top - slop && point.y() <= column.bottom;
}

bool Snowfall::isSettled() const
{
    if (mode_ == Mode::Off || mode_ == Mode::Still)
        return true;
    return mode_ == Mode::Resting && presence_ <= 0 && hop_ <= 0 && hopVelocity_ <= 0 && chunks_.isEmpty();
}

} // namespace Holiday
