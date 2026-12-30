#pragma once

#include <QQmlEngine>
#include <QtQml/qqmlregistration.h>

#include "SwipeOut.h"

namespace Ui {

// When a swiped row leaves the queue is in common, once for both fronts (the
// desktop's queue reads the same header).
struct SwipeOutType {
    Q_GADGET
    QML_FOREIGN(Swipe::OutRule)
    QML_NAMED_ELEMENT(SwipeOut)
    QML_SINGLETON

public:
    static Swipe::OutRule* create(QQmlEngine*, QJSEngine*)
    {
        auto* instance = &Swipe::OutRule::instance();
        QQmlEngine::setObjectOwnership(instance, QQmlEngine::CppOwnership);
        return instance;
    }
};

} // namespace Ui
