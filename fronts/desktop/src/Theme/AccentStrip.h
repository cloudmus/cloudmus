#pragma once

#include <QPainter>
#include <QRectF>

#include "Tokens.h"

namespace Theme {

// The accent strip at the edge of the list row that's current, as on mobile
// (TrackRow.qml): a thin pill, short of the row's top and bottom.
inline void paintAccentStrip(QPainter* painter, const QRectF& row, Qt::Edge edge)
{
    constexpr qreal kWidth = 3;
    constexpr qreal kMarginShare = 1.0 / 6; // of the row's height, at either end
    const qreal margin = row.height() * kMarginShare;
    const qreal left = edge == Qt::RightEdge ? row.right() - kWidth : row.left();
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    painter->setBrush(palette().accent);
    painter->drawRoundedRect(
        QRectF(left, row.top() + margin, kWidth, row.height() - 2 * margin), kWidth / 2, kWidth / 2);
    painter->restore();
}

} // namespace Theme
