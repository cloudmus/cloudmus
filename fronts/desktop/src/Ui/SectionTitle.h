#pragma once

#include <QPainter>
#include <QWidget>

#include "Spacing.h"
#include "Tokens.h"
#include "Typography.h"

namespace Ui {

// A section heading, same LabelUpper treatment as the sidebar's "PLAYLISTS".
// Painted with the current Theme::palette() at paint time (no QSS).
class SectionTitle : public QWidget {
public:
    SectionTitle(const QString& text, QWidget* parent)
        : QWidget(parent)
        , text_(text.toUpper())
    {
        setFixedHeight(QFontMetrics(Theme::font(Theme::TextStyle::LabelUpper)).height() + Theme::Spacing::space1);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    }

    QSize sizeHint() const override
    {
        return { QFontMetrics(Theme::font(Theme::TextStyle::LabelUpper)).horizontalAdvance(text_), height() };
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setFont(Theme::font(Theme::TextStyle::LabelUpper));
        painter.setPen(Theme::palette().inkTertiary);
        painter.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter, text_);
    }

private:
    QString text_;
};

} // namespace Ui
