#include "PulsingLogo.h"

#include <QMouseEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>

#include "AudioPulse.h"
#include "LogoSound.h"
#include "Season.h"

namespace Ui {

namespace {

constexpr qreal kBeatSwell = 0.18; // growth at a full-strength beat
constexpr qreal kLevelSwell = 0.05; // growth at full loudness
constexpr int kSettleMs = 380;
// The logo's own sound: it's the logo's, so it swells harder, and settles
// slower, as the handpan rings.
constexpr qreal kStrikeSwell = 0.32;
constexpr qreal kSoundLevelSwell = 0.08;
constexpr int kStrikeSettleMs = 480;
// The boom its last strike starts: the largest of all, for as long as it's heard.
constexpr qreal kBoomSwell = 0.5;
// santa_hat.svg's side, and how far up from the center it's drawn, of the logo's.
constexpr qreal kHatSide = 1.5;
constexpr qreal kHatTop = 0.68;

} // namespace

PulsingLogo::PulsingLogo(ViewModel::AudioPulse& pulse, ViewModel::LogoSound& sound, int side,
    bool holidayMood, QWidget* parent)
    : QWidget(parent)
    , pulse_(pulse)
    , sound_(sound)
    , renderer_(QStringLiteral(":/icons/icons/logo.svg"))
    , side_(side)
{
    // The room for the largest swell is part of the widget's size: a fixed
    // size is the point here (the layout must not move as the logo grows).
    const qreal largest = std::max(kBeatSwell + kLevelSwell, kBoomSwell + kSoundLevelSwell);
    const int room = int(side * largest) / 2 + 1;
    setFixedSize(side + 2 * room, side + 2 * room);
    setCursor(Qt::PointingHandCursor);

    if (holidayMood && Holiday::isNow())
        hat_.load(QStringLiteral(":/icons/icons/santa_hat.svg"));

    clock_.start();
    connect(&ticker_, &FrameTicker::frame, this, &PulsingLogo::sample);
    connect(&pulse_, &ViewModel::AudioPulse::beat, this, [this](float strength) {
        beat_ = strength;
        beatMs_ = clock_.elapsed();
        requestFrame();
    });
    connect(&sound_, &ViewModel::LogoSound::hit, this, [this](float strength) {
        strike_ = strength;
        strikeMs_ = clock_.elapsed();
        requestFrame();
    });
    connect(&pulse_, &ViewModel::AudioPulse::levelChanged, this, &PulsingLogo::requestFrame);
    connect(&sound_, &ViewModel::LogoSound::boomChanged, this, &PulsingLogo::requestFrame);
    connect(&sound_, &ViewModel::LogoSound::levelChanged, this, &PulsingLogo::requestFrame);
}

void PulsingLogo::requestFrame()
{
    if (isVisible())
        ticker_.start();
}

void PulsingLogo::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    requestFrame();
}

void PulsingLogo::hideEvent(QHideEvent* event)
{
    ticker_.stop();
    QWidget::hideEvent(event);
}

void PulsingLogo::sample()
{
    const qint64 now = clock_.elapsed();
    // The former OutCubic decay, evaluated at the common clock's time.
    const auto envelope = [now](qint64 start, int duration, qreal strength) {
        const qreal left = qBound(0.0, 1.0 - double(now - start) / duration, 1.0);
        return strength * left * left * left;
    };
    const qreal scale = 1 + kBeatSwell * envelope(beatMs_, kSettleMs, beat_) + kLevelSwell * pulse_.level()
        + std::max(kStrikeSwell * envelope(strikeMs_, kStrikeSettleMs, strike_), kBoomSwell * sound_.boom())
        + kSoundLevelSwell * sound_.level();
    if (!qFuzzyCompare(scale_, scale)) {
        scale_ = scale;
        update();
    }
    if (now - beatMs_ >= kSettleMs && now - strikeMs_ >= kStrikeSettleMs)
        ticker_.stop();
}

void PulsingLogo::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton)
        sound_.play();
    QWidget::mousePressEvent(event);
}

void PulsingLogo::paintEvent(QPaintEvent*)
{
    const qreal size = side_ * scale_;

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    renderer_.render(&painter, QRectF((width() - size) / 2, (height() - size) / 2, size, size));
    if (hat_.isValid()) {
        const qreal side = size * kHatSide;
        // Out of room above, a swelling logo pushes up into its hat.
        const qreal down = std::max(0.0, size * kHatTop - height() / 2.0);
        hat_.render(&painter, QRectF((width() - side) / 2, (height() - side) / 2 + down, side, side));
    }
}

} // namespace Ui
