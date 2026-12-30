#include "Snowfall.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace Holiday {

namespace {
constexpr qreal kPi = std::numbers::pi;
// One flake for this much of the scene at the flakes' own scale, px².
constexpr qreal kAreaPerFlake = 1835;
constexpr int kMaxFlakes = 200;
constexpr qreal kPresenceMs = 2500;
constexpr qreal kFarSpeed = 16; // per second
constexpr qreal kNearSpeed = 54;
constexpr qreal kLandingShare = 0.71;
constexpr qreal kLandedMs = 2400; // until a flake is one with the drift
constexpr qreal kGustFallMs = 310;
// How long the drift takes for most of what's left of its growth, and of what
// has piled up over its height to settle.
constexpr qreal kGrowthMs = 75000;
constexpr qreal kSinkMs = kGrowthMs / 9;
constexpr qreal kHemReach = 7.6;
// Pieces that slide off by themselves: how far apart in time, how much of the
// cover's width each takes, and what share of the height stays there.
constexpr qreal kShedEveryMs[] = { 12000, 26000 };
constexpr qreal kShedWidth[] = { 0.28, 0.5 };
constexpr qreal kShedLeaves[] = { 0.2, 0.4 };
constexpr int kGrains = 95;
constexpr int kMaxChunks = 260;
// The drift that lies there while power is saved.
constexpr qreal kStillShare = 0.5;
// Lower than this there's nothing to see, or to hit.
constexpr qreal kLeastDrift = 0.4;
constexpr qreal kLeastHit = 1.5;
}

Snowfall::Snowfall(quint32 seed)
    : random_(seed)
    , heights_(kColumns, 0.0)
{
    reshape();
}

qreal Snowfall::random(qreal from, qreal to) { return from + (to - from) * random_.generateDouble(); }

qreal Snowfall::flakeScale() const { return cover_.isEmpty() ? 1 : std::clamp(scale(), 0.8, 2.0); }

qreal Snowfall::columnX(int column) { return 3 + (kSide - 6) * column / (kColumns - 1); }

int Snowfall::columnAt(qreal x) { return std::clamp(qRound((x - 3) / (kSide - 6) * (kColumns - 1)), 0, kColumns - 1); }

qreal Snowfall::highest() const { return *std::max_element(heights_.cbegin(), heights_.cend()); }

qreal Snowfall::driftHeight() const { return std::min(1.0, highest() / (kSide * kDriftShare)); }

void Snowfall::reshape()
{
    // A few waves, no two drifts alike, rounded off at the cover's corners.
    qreal phase[7];
    for (qreal& value : phase)
        value = random(0, 2 * kPi);
    shape_.clear();
    hem_.clear();
    for (int i = 0; i < kColumns; ++i) {
        const qreal at = qreal(i) / (kColumns - 1);
        const qreal ends = std::pow(std::max(0.0, std::sin(kPi * at)), 0.42);
        shape_.append(ends
            * (0.74 + 0.15 * std::sin(at * 6 + phase[0]) + 0.08 * std::sin(at * 15 + phase[1])
                + 0.03 * std::sin(at * 41 + phase[2])));
        hem_.append(ends
            * (0.62 + 0.28 * std::sin(at * 11 + phase[3]) + 0.16 * std::sin(at * 27 + phase[4])
                + 0.1 * std::sin(at * 63 + phase[5])));
    }
    grains_.clear();
    for (int i = 0; i < kGrains; ++i) {
        const qreal depth = random(0, 1);
        grains_.append(Grain { random(0.015, 0.985) * kSide, depth * depth * 0.3, random(0.8, 2.7) });
    }
}

void Snowfall::setScene(const QSizeF& size, const QRectF& cover, qreal headroom)
{
    size_ = size;
    cover_ = cover;
    headroom_ = std::max<qreal>(0, headroom);
    const qreal area = size.width() * size.height() / (kAreaPerFlake * flakeScale() * flakeScale());
    const auto wanted = std::min<qsizetype>(kMaxFlakes, qsizetype(area));
    while (flakes_.size() > wanted)
        flakes_.removeLast();
    while (flakes_.size() < wanted) {
        flakes_.append(Falling { });
        respawn(flakes_.last(), true);
    }
}

void Snowfall::respawn(Falling& flake, bool anywhere)
{
    flake.depth = random(0, 1);
    flake.phase = random(0, 2 * kPi);
    flake.lands = random(0, 1) < kLandingShare;
    flake.at = QPointF(random(0, 1), anywhere ? random(0, 1) : random(-0.06, -0.01));
    // Half of them over the cover, for the drift to be seen growing of them.
    if (!cover_.isEmpty() && random(0, 1) < 0.5)
        flake.at.setX((cover_.left() + random(-0.04, 1.04) * cover_.width()) / size_.width());
}

void Snowfall::clearMotion()
{
    presence_ = 0;
    gust_ = 0;
    sliding_ = false;
    landed_.clear();
    chunks_.clear();
}

void Snowfall::setMode(Mode mode)
{
    if (mode == mode_)
        return;
    mode_ = mode;
    if (mode == Mode::Off) {
        clearMotion();
        heights_.fill(0);
    } else if (mode == Mode::Still) {
        clearMotion();
        for (int i = 0; i < kColumns; ++i)
            heights_[i] = std::max(heights_[i], kSide * kDriftShare * shape_[i] * kStillShare);
    }
}

void Snowfall::step(qreal dtMs)
{
    if (mode_ == Mode::Off || mode_ == Mode::Still)
        return;
    timeMs_ += dtMs;
    presence_ = std::clamp(presence_ + (mode_ == Mode::Falling ? dtMs : -dtMs) / kPresenceMs, 0.0, 1.0);
    gust_ *= std::exp(-dtMs / kGustFallMs);
    stepFlakes(dtMs);
    if (sliding_)
        stepSlide(dtMs);
    else
        stepDrift(dtMs);

    for (Landed& flake : landed_)
        flake.ageMs += dtMs;
    landed_.removeIf([](const Landed& flake) { return flake.ageMs >= kLandedMs; });
    for (Chunk& chunk : chunks_) {
        chunk.velocity.ry() += chunk.gravity * dtMs / 1000;
        chunk.at += chunk.velocity * dtMs / 1000;
        chunk.ageMs += dtMs;
    }
    chunks_.removeIf([](const Chunk& chunk) { return chunk.ageMs >= chunk.lifeMs; });
}

void Snowfall::stepFlakes(qreal dtMs)
{
    if (size_.isEmpty())
        return;
    const qreal dt = dtMs / 1000 * flakeScale();
    const bool landing = mode_ == Mode::Falling && !(sliding_ && whole_) && !cover_.isEmpty();
    const qreal up = risen();
    for (Falling& flake : flakes_) {
        const qreal fall = (kFarSpeed + (kNearSpeed - kFarSpeed) * flake.depth) * (1 + 1.5 * gust_);
        const qreal sway = std::sin(timeMs_ / 1250 + flake.phase) * (5 + 46 * gust_);
        flake.at += QPointF(sway * dt / size_.width(), fall * dt / size_.height());
        if (landing && flake.lands) {
            const qreal x = (flake.at.x() * size_.width() - cover_.left()) / scale();
            const qreal y = (flake.at.y() * size_.height() - cover_.top()) / scale();
            if (x > 6 && x < kSide - 6 && y < 8 && y >= 1 - heights_[columnAt(x)] * up) {
                land(x, (0.9 + 2.1 * flake.depth) * flakeScale() / scale());
                respawn(flake, false);
                continue;
            }
        }
        if (flake.at.y() > 1.01)
            respawn(flake, false);
    }
}

void Snowfall::land(qreal x, qreal radius)
{
    landed_.append(Landed { x, radius, 0 });
    // A small heap where it fell, that the drift then levels.
    const int at = columnAt(x);
    for (int i = std::max(0, at - 7); i <= std::min(kColumns - 1, at + 7); ++i)
        heights_[i] += radius * 0.5 * std::exp(-(i - at) * (i - at) / 6.2) * std::min(1.0, shape_[i] * 2);
}

void Snowfall::stepDrift(qreal dtMs)
{
    if (cover_.isEmpty())
        return;
    const QList<qreal> before = heights_;
    const qreal levelled = std::min(0.45, dtMs * 0.004);
    for (int i = 0; i < kColumns; ++i) {
        const qreal full = kSide * kDriftShare * shape_[i];
        if (i > 0 && i < kColumns - 1)
            heights_[i] += levelled * ((before[i - 1] + before[i + 1]) / 2 - before[i]);
        if (heights_[i] > full)
            heights_[i] += (full - heights_[i]) * (1 - std::exp(-dtMs / kSinkMs));
        else if (mode_ == Mode::Falling)
            heights_[i] += (full - heights_[i]) * (1 - std::exp(-dtMs / kGrowthMs));
    }
    if (mode_ == Mode::Falling && timeMs_ >= nextShedMs_ && driftHeight() > kShedShare)
        shed();
}

void Snowfall::beat(float strength)
{
    // Much of dance music has only weak ones (Playback::BeatDetector): they are
    // to be seen too.
    if (mode_ == Mode::Falling)
        gust_ = std::max(gust_, std::min(1.0, 0.35 + 0.65 * strength));
}

void Snowfall::collapse(std::optional<qreal> x)
{
    if (mode_ == Mode::Off || mode_ == Mode::Still || (sliding_ && whole_) || highest() < kLeastDrift)
        return;
    whole_ = true;
    left_ = QList<qreal>(kColumns, 0.0);
    slideFrom(x && !cover_.isEmpty() ? (*x - cover_.left()) / scale() : random(0.3, 0.7) * kSide);
}

void Snowfall::shed()
{
    if (mode_ != Mode::Falling || sliding_ || highest() < kLeastDrift)
        return;
    nextShedMs_ = timeMs_ + random(kShedEveryMs[0], kShedEveryMs[1]);
    whole_ = false;
    left_ = heights_;
    const int middle = int(std::max_element(heights_.cbegin(), heights_.cend()) - heights_.cbegin());
    const qreal reach = random(kShedWidth[0], kShedWidth[1]) * kColumns / 2;
    const qreal leaves = random(kShedLeaves[0], kShedLeaves[1]);
    const qreal phase = random(0, 2 * kPi);
    for (int i = 0; i < kColumns; ++i) {
        const qreal away = std::abs(i - middle) / reach;
        if (away >= 1)
            continue;
        // Steep at its ends, uneven in between.
        const qreal taken = std::min(1.0, (1 - away) * 3.5) * (1 + 0.12 * std::sin(i * 0.45 + phase));
        left_[i] = heights_[i] * std::clamp(1 - (1 - leaves) * taken, 0.0, 1.0);
    }
    slideFrom(columnX(middle));
}

void Snowfall::slideFrom(qreal from)
{
    sliding_ = true;
    slideMs_ = 0;
    gone_ = QList<bool>(kColumns, false);
    slideAtMs_.clear();
    // Outwards from where it gave way, but in lumps, not as one line.
    const qreal phase = random(0, 2 * kPi);
    for (int i = 0; i < kColumns; ++i) {
        const qreal lumps = 90 + 58 * std::sin(i * 0.28 + phase) + 41 * std::sin(i * 0.093) + random(0, 58);
        slideAtMs_.append(std::max(0.0, std::abs(columnX(i) - from) * 1.7 + lumps));
    }
}

void Snowfall::stepSlide(qreal dtMs)
{
    slideMs_ += dtMs;
    bool left = false;
    for (int i = 0; i < kColumns; ++i) {
        if (gone_[i]) {
            const qreal over = std::max(0.0, heights_[i] - left_[i]);
            heights_[i] -= over * (1 - std::exp(-dtMs / 110));
            left = left || over > kLeastDrift;
            continue;
        }
        left = true;
        if (slideMs_ < slideAtMs_[i])
            continue;
        gone_[i] = true;
        const qreal lost = heights_[i] - left_[i];
        const int pieces = lost > 9 ? 3 : lost > 1 ? 1 : 0;
        for (int piece = 0; piece < pieces && chunks_.size() < kMaxChunks; ++piece) {
            const qreal size = random(0, 1);
            chunks_.append(
                Chunk { QPointF(columnX(i) + random(-1.5, 1.5), 1 - (heights_[i] - random(0, 1) * lost) * risen()),
                    QPointF(random(-4, 4), random(4, 54)), random(170, 430), 1.2 + 4.5 * size * size, 0,
                    random(1000, 1700) });
        }
    }
    if (!left) {
        sliding_ = false;
        if (whole_) {
            heights_.fill(0);
            landed_.clear();
            reshape();
        }
    }
}

qreal Snowfall::risen() const
{
    const qreal over = highest() * scale();
    return over > headroom_ ? headroom_ / over : 1;
}

QList<Snowfall::Flake> Snowfall::falling() const
{
    QList<Flake> flakes;
    if (presence_ <= 0)
        return flakes;
    flakes.reserve(flakes_.size());
    for (const Falling& flake : flakes_) {
        flakes.append(Flake { QPointF(flake.at.x() * size_.width(), flake.at.y() * size_.height()),
            (0.9 + 2.1 * flake.depth) * flakeScale(), presence_ * (0.35 + 0.6 * flake.depth) });
    }
    return flakes;
}

QList<Snowfall::Column> Snowfall::drift() const
{
    QList<Column> columns;
    if (mode_ == Mode::Off || cover_.isEmpty() || highest() < kLeastDrift)
        return columns;
    const qreal up = risen();
    columns.reserve(kColumns);
    for (int i = 0; i < kColumns; ++i) {
        // Where there's little snow, little of it hangs down.
        qreal there = 0;
        const int first = std::max(0, i - 4);
        const int last = std::min(kColumns - 1, i + 4);
        for (int near = first; near <= last; ++near)
            there += std::min(1.0, heights_[near] / 6);
        there /= last - first + 1;
        const qreal edge = 1 + heights_[i] * (1 - up);
        const auto y = [this](qreal down) { return cover_.top() + down * scale(); };
        columns.append(Column { cover_.left() + columnX(i) * scale(), y(1 - heights_[i] * up), y(edge),
            y(edge + kHemReach * there * hem_[i]) });
    }
    return columns;
}

QList<Snowfall::Flake> Snowfall::powder() const
{
    QList<Flake> flakes;
    if (mode_ == Mode::Off || cover_.isEmpty())
        return flakes;
    const qreal up = risen();
    const auto add = [&](qreal x, qreal y, qreal radius, qreal opacity) {
        flakes.append(Flake { cover_.topLeft() + QPointF(x, y) * scale(), radius * scale(), opacity });
    };
    for (const Grain& grain : grains_) {
        const qreal height = heights_[columnAt(grain.x)];
        if (height > 1.2)
            add(grain.x, 1 - height * up + grain.radius * 0.3 + grain.depth * height, grain.radius, 0.92);
    }
    for (const Landed& flake : landed_) {
        const qreal age = flake.ageMs / kLandedMs;
        add(flake.x, 1 - heights_[columnAt(flake.x)] * up - flake.radius * 0.55 * (1 - age), flake.radius,
            1 - age * age);
    }
    return flakes;
}

QList<Snowfall::Flake> Snowfall::avalanche() const
{
    QList<Flake> flakes;
    flakes.reserve(chunks_.size());
    for (const Chunk& chunk : chunks_) {
        flakes.append(Flake {
            cover_.topLeft() + chunk.at * scale(), chunk.radius * scale(), 0.95 * (1 - chunk.ageMs / chunk.lifeMs) });
    }
    return flakes;
}

bool Snowfall::hitsDrift(const QPointF& point, qreal slop) const
{
    if (mode_ == Mode::Off || cover_.isEmpty() || point.x() < cover_.left() || point.x() > cover_.right())
        return false;
    const qreal height = heights_[columnAt((point.x() - cover_.left()) / scale())];
    if (height < kLeastHit)
        return false;
    const qreal down = (point.y() - cover_.top()) / scale();
    const qreal up = risen();
    return down >= 1 - height * up - slop / scale() && down <= 1 + height * (1 - up) + kHemReach / 2;
}

bool Snowfall::isSettled() const
{
    if (mode_ == Mode::Off || mode_ == Mode::Still)
        return true;
    return mode_ == Mode::Resting && presence_ <= 0 && !sliding_ && landed_.isEmpty() && chunks_.isEmpty();
}

} // namespace Holiday
