#pragma once

#include <QColor>
#include <QImage>
#include <QString>
#include <QStringList>

#include <functional>

#include "Slides.h"

class QPainter;

// The introduction's pictures, in white over the generated background.
namespace Intro {

// What a front has for them.
struct ArtContext {
    Device device = Device::Computer;
    QColor accent;
    // The sources' icons, as `icon` takes them.
    QStringList sourceIcons;
    // An icon, square, `pixels` of the device's across: one of the app's
    // symbols by its name, "logo", "cloud" (stretched to the square) or one of
    // `sourceIcons`. In `color`; an invalid one leaves it its own.
    std::function<QImage(const QString& name, const QColor& color, int pixels)> icon;
};

// How far from the middle a picture reaches, as a share of its side.
constexpr qreal kArtReach = 0.58;

// Draws `art` (Slide::art) around the painter's origin, about `side` across,
// as it is `ms` into its endless motion.
void paintArt(QPainter& painter, const QString& art, qreal side, qint64 ms, const ArtContext& context);

} // namespace Intro
