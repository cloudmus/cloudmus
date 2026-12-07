#include "Introduction.h"

#include "Settings.h"
#include "Slides.h"

namespace App {

namespace {
int slideCount() { return int(Intro::slides(Intro::Device::Computer).size()); }
} // namespace

Introduction::Introduction(Config::Settings& settings, QObject* parent)
    : QObject(parent)
    , settings_(settings)
{
}

void Introduction::openIfNew()
{
    // Settled at the first launch that knows of the slides: by the next one
    // a new install has left its traces too.
    if (!settings_.introductionSeen())
        settings_.setIntroductionSeen(
            settings_.starPromptLastUsageDay().isValid() || !settings_.windowGeometry().isEmpty());
    if (!*settings_.introductionSeen())
        open();
}

bool Introduction::onLast() const { return current_ == slideCount() - 1; }

void Introduction::open()
{
    if (open_)
        return;
    goTo(0);
    open_ = true;
    emit openChanged();
}

void Introduction::close()
{
    if (!open_)
        return;
    open_ = false;
    settings_.setIntroductionSeen(true);
    emit openChanged();
}

void Introduction::goTo(int index)
{
    index = qBound(0, index, slideCount() - 1);
    if (index == current_)
        return;
    current_ = index;
    emit currentChanged();
}

} // namespace App
