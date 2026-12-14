#pragma once

#include <QPainter>
#include <QWidget>

#include "Radius.h"
#include "Tokens.h"

namespace Ui {

// A block of a page: a rounded box a step off the page's background.
class Card : public QWidget {
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Theme::Palette& pal = Theme::palette();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(pal.border, 1));
        painter.setBrush(pal.surface100);
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), Theme::Radius::md, Theme::Radius::md);
    }
};

} // namespace Ui
