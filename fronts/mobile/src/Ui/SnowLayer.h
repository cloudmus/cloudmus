#pragma once

#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

#include "Snow.h"

namespace Ui {

// The holidays' snow (Holiday::Snow, in common, once for both fronts).
struct SnowType {
    Q_GADGET
    QML_FOREIGN(Holiday::Snow)
    QML_NAMED_ELEMENT(Snow)
};

// Draws a Snow in its scene's coordinates: what falls behind the cover, or
// (`front`) the drift on it and its avalanche. As geometry, not a painted
// picture the size of the screen on every frame. Nothing without a GPU.
class SnowLayer : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(Holiday::Snow* snow READ snow WRITE setSnow NOTIFY snowChanged)
    Q_PROPERTY(bool front MEMBER front_ NOTIFY frontChanged)

public:
    explicit SnowLayer(QQuickItem* parent = nullptr);

    Holiday::Snow* snow() const { return snow_; }
    void setSnow(Holiday::Snow* snow);

signals:
    void snowChanged();
    void frontChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;

private:
    QPointer<Holiday::Snow> snow_;
    bool front_ = false;
};

} // namespace Ui
