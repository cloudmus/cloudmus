#pragma once

#include <QQmlEngine>
#include <QtQml/qqmlregistration.h>

#include "AmbientClock.h"
#include "PlaybackSampler.h"
#include "PowerSaver.h"

namespace Ui {

// Android's UI links only cloudmus-common. Foreign wrappers expose its
// types to QML without making the common library depend on Qt QML.
// The singletons share the same saver and clock with C++ consumers.
struct PowerSaverType {
    Q_GADGET
    QML_FOREIGN(Power::PowerSaver)
    QML_NAMED_ELEMENT(PowerSaver)
    QML_SINGLETON

public:
    static Power::PowerSaver* create(QQmlEngine*, QJSEngine*)
    {
        auto* instance = &Power::PowerSaver::instance();
        QQmlEngine::setObjectOwnership(instance, QQmlEngine::CppOwnership);
        return instance;
    }
};

// C++ and QML consumers must subscribe to the same process-wide timer.
struct AmbientClockType {
    Q_GADGET
    QML_FOREIGN(Power::AmbientClock)
    QML_NAMED_ELEMENT(CoreAmbientClock)
    QML_SINGLETON

public:
    static Power::AmbientClock* create(QQmlEngine*, QJSEngine*)
    {
        auto* instance = &Power::AmbientClock::instance();
        QQmlEngine::setObjectOwnership(instance, QQmlEngine::CppOwnership);
        return instance;
    }
};

// Replica sampling stays in common, available without the playback core.
struct PlaybackSamplerType {
    Q_GADGET
    QML_FOREIGN(Power::PlaybackSampler)
    QML_NAMED_ELEMENT(PlaybackSampler)
};

} // namespace Ui
