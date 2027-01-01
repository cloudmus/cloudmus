#pragma once

#include <QList>
#include <QString>

// The introduction a first launch shows: what CloudMus does and how to start.
// What's told is here, for both fronts.
namespace Intro {

// What the app runs on: a few words differ.
enum class Device {
    Phone,
    Computer
};

struct Slide {
    // Resource path of the slide's Lottie picture (e.g. ":/intro/logo.json").
    QString art;
    // The background's seed (Covers::meshAuraImage()): each slide's own, for
    // the colors to change as they go by.
    QString seed;
    QString title;
    QString text;
};

// In the current language.
QList<Slide> slides(Device device);

} // namespace Intro
