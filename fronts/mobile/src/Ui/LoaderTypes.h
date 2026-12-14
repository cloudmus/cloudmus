#pragma once

#include <QQmlEngine>
#include <QtQml/qqmlregistration.h>

#include "LoaderStyle.h"

namespace Ui {

// What CircularLoader.qml looks like and how it moves is in common, once for
// both fronts (the desktop's loader reads the same header).
struct LoaderStyleType {
    Q_GADGET
    QML_FOREIGN(Loader::Style)
    QML_NAMED_ELEMENT(LoaderStyle)
    QML_SINGLETON

public:
    static Loader::Style* create(QQmlEngine*, QJSEngine*)
    {
        auto* instance = &Loader::Style::instance();
        QQmlEngine::setObjectOwnership(instance, QQmlEngine::CppOwnership);
        return instance;
    }
};

} // namespace Ui
