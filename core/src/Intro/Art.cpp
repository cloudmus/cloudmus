#include "Art.h"

#include <QEasingCurve>
#include <QPainter>
#include <QPolygonF>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace Intro {

namespace {

constexpr qreal kPi = std::numbers::pi;

QColor white(qreal alpha) { return QColor::fromRgbF(1, 1, 1, alpha); }
const QColor kGlass = white(0.16);
const QColor kGlassEdge = white(0.38);

// 0..1, over and over.
qreal phase(qint64 ms, int period) { return qreal(ms % period) / period; }

// Up and down a little, forever.
qreal floating(qint64 ms, qreal amplitude, int period = 3200)
{
    return -amplitude * std::cos(2 * kPi * phase(ms, period));
}

void disc(QPainter& painter, const QPointF& center, qreal side, const QBrush& fill, const QPen& pen = Qt::NoPen)
{
    painter.setBrush(fill);
    painter.setPen(pen);
    painter.drawEllipse(center, side / 2, side / 2);
}

void box(QPainter& painter, const QRectF& rect, qreal radius, const QBrush& fill, const QPen& pen = Qt::NoPen)
{
    painter.setBrush(fill);
    painter.setPen(pen);
    painter.drawRoundedRect(rect, radius, radius);
}

QRectF around(const QPointF& center, qreal width, qreal height)
{
    return { center.x() - width / 2, center.y() - height / 2, width, height };
}

// The painter and what the pictures are made with.
struct Canvas {
    QPainter& painter;
    const ArtContext& context;

    QColor accent() const { return context.accent; }

    void icon(const QString& name, const QRectF& rect, const QColor& color) const
    {
        const int pixels = qCeil(std::max(rect.width(), rect.height()) * painter.device()->devicePixelRatioF());
        const QImage image = context.icon(name, color, pixels);
        painter.drawImage(rect, image, QRectF(image.rect()));
    }
    void glyph(const QString& name, const QPointF& center, qreal side, const QColor& color) const
    {
        icon(name, around(center, side, side), color);
    }
    void logo(const QPointF& center, qreal side) const { glyph(QStringLiteral("logo"), center, side, QColor()); }
    void cloud(const QPointF& center, qreal width, const QColor& color) const
    {
        icon(QStringLiteral("cloud"), around(center, width, width * 5 / 8), color);
    }
};

// The logo among clouds drifting by.
void paintLogo(const Canvas& canvas, qreal side, qint64 ms)
{
    QPainter& painter = canvas.painter;
    disc(painter, { }, side * 0.72 * (0.99 - 0.07 * std::cos(2 * kPi * phase(ms, 3200))), white(0.12));
    disc(painter, { }, side * 0.52, white(0.14));
    struct Cloud {
        qreal x, y, width, opacity;
        int period;
    };
    static constexpr Cloud kClouds[] = {
        { -0.36, -0.30, 0.30, 0.55, 3600 },
        { 0.34, -0.20, 0.22, 0.45, 4200 },
        { -0.30, 0.30, 0.20, 0.40, 3900 },
        { 0.30, 0.32, 0.28, 0.60, 3300 },
    };
    for (const Cloud& c : kClouds)
        canvas.cloud({ side * c.x, side * c.y + floating(ms, side / 60, c.period) }, side * c.width, white(c.opacity));
    canvas.logo({ 0, floating(ms, side / 90) }, side * 0.38);
}

QString deviceIcon(const Canvas& canvas)
{
    return canvas.context.device == Device::Phone ? QStringLiteral("smartphone") : QStringLiteral("computer");
}

// Sources going round the logo: the app's own outside; the device, a folder
// and a song inside, the other way round.
void paintSources(const Canvas& canvas, qreal side, qint64 ms)
{
    QPainter& painter = canvas.painter;
    const qreal outer = side * 0.45;
    const qreal inner = side * 0.28;
    const QPen edge(kGlassEdge, 1);
    disc(painter, { }, outer * 2, Qt::NoBrush, edge);
    disc(painter, { }, inner * 2, Qt::NoBrush, edge);
    disc(painter, { }, side * 0.3, kGlass, edge);
    canvas.logo({ }, side * 0.18);

    const auto orbit = [&](const QStringList& icons, qreal radius, qreal badge, qreal turn) {
        for (int i = 0; i < icons.size(); ++i) {
            const qreal angle = 2 * kPi * (qreal(i) / icons.size() + turn);
            const QPointF center(std::cos(angle) * radius, std::sin(angle) * radius);
            disc(painter, center, badge, Qt::white);
            canvas.glyph(icons[i], center, badge * 0.52, canvas.accent());
        }
    };
    orbit(canvas.context.sourceIcons, outer, side * 0.18, phase(ms, 48000) - 0.25);
    orbit({ deviceIcon(canvas), QStringLiteral("folder"), QStringLiteral("music_note") }, inner, side * 0.13,
        1.0 / 12 - phase(ms, 36000));
}

// Rings going out from the radio, on and on, and what plays under it.
void paintWave(const Canvas& canvas, qreal side, qint64 ms)
{
    QPainter& painter = canvas.painter;
    const qreal unit = side / 360;
    const qreal clock = phase(ms, 3000);
    for (int i = 0; i < 3; ++i) {
        const qreal share = std::fmod(clock + i / 3.0, 1.0);
        disc(painter, { }, side * 0.95 * (0.36 + 0.64 * share), Qt::NoBrush, QPen(white(0.75 * (1 - share)), 2 * unit));
    }
    disc(painter, { }, side * 0.5, kGlass);
    disc(painter, { }, side * 0.34, Qt::white);
    canvas.glyph(QStringLiteral("radio"), { }, side * 0.17, canvas.accent());

    // Each bar's beats in a round of the rings, and where it starts.
    static constexpr qreal kBars[][2] = { { 2, 0.0 }, { 3, 0.3 }, { 2, 0.6 }, { 1, 0.15 } };
    const qreal barWidth = 4 * unit;
    const qreal gap = 3 * unit;
    const qreal barsHeight = 16 * unit;
    const qreal barsWidth = 4 * barWidth + 3 * gap;
    const QRectF pill(-(barsWidth + 28 * unit) / 2, side * 0.28, barsWidth + 28 * unit, 34 * unit);
    box(painter, pill, pill.height() / 2, kGlass, QPen(kGlassEdge, 1));
    for (int i = 0; i < 4; ++i) {
        const qreal height = barsHeight * (0.3 + 0.7 * std::abs(std::sin(kPi * (clock * kBars[i][0] + kBars[i][1]))));
        box(painter,
            QRectF(
                -barsWidth / 2 + i * (barWidth + gap), pill.center().y() + barsHeight / 2 - height, barWidth, height),
            barWidth / 2, Qt::white);
    }
}

// Covers, the front one being saved; no internet, and it plays on.
void paintOffline(const Canvas& canvas, qreal side, qint64 ms)
{
    QPainter& painter = canvas.painter;
    const qreal unit = side / 360;
    const qreal cover = side * 0.5;
    const qreal radius = 12 * unit;
    const QRectF square(-cover / 2, -cover / 2, cover, cover);
    struct Back {
        qreal x, angle, fill;
    };
    for (const Back& back : { Back { -0.17, -12, 0.20 }, Back { 0.17, 11, 0.26 } }) {
        painter.save();
        painter.translate(side * back.x, 6 * unit);
        painter.rotate(back.angle);
        box(painter, square, radius, white(back.fill), QPen(kGlassEdge, 1));
        canvas.glyph(QStringLiteral("music_note"), { }, cover * 0.36, white(0.8));
        painter.restore();
    }

    painter.save();
    painter.translate(0, -6 * unit + floating(ms, 6 * unit));
    box(painter, square, radius, Qt::white);
    canvas.glyph(QStringLiteral("album"), { }, cover * 0.46, canvas.accent());
    // Round and round, then again.
    const qreal badge = side * 0.24;
    const QPointF at(cover / 2 - badge * 0.12, cover / 2 - badge * 0.12);
    disc(painter, at, badge, canvas.accent(), QPen(Qt::white, 3 * unit));
    const qreal progress = QEasingCurve(QEasingCurve::InOutQuad).valueForProgress(std::min(1.0, ms % 2900 / 2200.0));
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(Qt::white, 3 * unit, Qt::SolidLine, Qt::RoundCap));
    const qreal ring = badge - 15 * unit;
    painter.drawArc(around(at, ring, ring), 90 * 16, -qRound(progress * 360 * 16));
    canvas.glyph(
        progress >= 1 ? QStringLiteral("check") : QStringLiteral("file_download"), at, badge * 0.42, Qt::white);
    painter.restore();

    const QPointF offline(-cover / 2 - side * 0.17, -cover / 2 - 4 * unit);
    disc(painter, offline, 44 * unit, kGlass, QPen(kGlassEdge, 1));
    canvas.glyph(QStringLiteral("cloud_off"), offline, 22 * unit, Qt::white);
}

// A source in a list of them; `lit`, 0 to 1, as it's picked.
void sourceRow(const Canvas& canvas, const QRectF& rect, const QString& icon, int index, qreal lit, qreal unit)
{
    QPainter& painter = canvas.painter;
    box(painter, rect, 8 * unit, white(0.12 + 0.83 * lit));
    const qreal side = std::min(rect.height() - 12 * unit, 34 * unit);
    const QPointF center(rect.left() + 8 * unit + side / 2, rect.center().y());
    const bool on = lit > 0.5;
    const QColor ink = on ? canvas.accent() : QColor(Qt::white);
    const QColor inside = on ? QColor(Qt::white) : canvas.accent();
    disc(painter, center, side, ink);
    if (icon == QLatin1String("cloud"))
        canvas.cloud(center, side * 0.62, inside);
    else
        canvas.glyph(icon, center, side * 0.56, inside);
    const qreal left = center.x() + side / 2 + 8 * unit;
    const qreal width = rect.right() - 8 * unit - left;
    QColor line = ink;
    line.setAlphaF(on ? 1 : 0.75);
    box(painter, QRectF(left, center.y() - 8 * unit, width * (0.9 - 0.12 * (index % 2)), 6 * unit), 3 * unit, line);
    line.setAlphaF(on ? 0.5 : 0.4);
    box(painter, QRectF(left, center.y() + 4 * unit, width * 0.55, 5 * unit), 2.5 * unit, line);
}

// The Library, in a phone: a source is tapped.
void paintStartOnPhone(const Canvas& canvas, qreal side, qint64 ms)
{
    QPainter& painter = canvas.painter;
    const qreal unit = side / 360;
    painter.translate(0, floating(ms, 4 * unit));
    const QRectF phone = around({ }, side * 0.6, side * 0.95);
    box(painter, phone, 22 * unit, kGlass, QPen(kGlassEdge, 1.5 * unit));
    box(painter, QRectF(phone.left() + 14 * unit, phone.top() + 18 * unit, phone.width() * 0.4, 8 * unit), 4 * unit,
        white(0.7));

    // The finger comes down, the row lights up, and it all settles again.
    const qreal time = ms % 3100;
    const auto between = [time](qreal from, qreal to) { return std::clamp((time - from) / (to - from), 0.0, 1.0); };
    const qreal tap = QEasingCurve(QEasingCurve::OutCubic).valueForProgress(between(600, 1500)) - between(2700, 3100);

    const qreal top = phone.top() + 42 * unit;
    const qreal gap = 6 * unit;
    const qreal rowHeight = (phone.bottom() - 14 * unit - top - 3 * gap) / 4;
    static const QString kRows[]
        = { QStringLiteral("smartphone"), QStringLiteral("cloud"), QStringLiteral("person"), QStringLiteral("folder") };
    for (int i = 0; i < 4; ++i)
        sourceRow(canvas,
            QRectF(phone.left() + 8 * unit, top + i * (rowHeight + gap), phone.width() - 16 * unit, rowHeight),
            kRows[i], i, i == 1 ? tap : 0, unit);

    if (tap > 0)
        disc(painter, { phone.left() + phone.width() * 0.62, top + rowHeight * 1.5 + gap },
            side * 0.2 * (0.4 + 0.8 * tap), Qt::NoBrush, QPen(white(0.9 * (1 - tap) + 0.1), 2.5 * unit));
}

// The player's window: a source in its sidebar is clicked, and its page asks
// to sign in.
void paintStart(const Canvas& canvas, qreal side, qint64 ms)
{
    QPainter& painter = canvas.painter;
    const qreal unit = side / 360;
    painter.translate(0, floating(ms, 4 * unit));
    const QRectF window(-side * 0.5, -side * 0.35, side, side * 0.7);
    box(painter, window, 14 * unit, kGlass, QPen(kGlassEdge, 1.5 * unit));

    // The pointer comes, clicks (`click` 0 to 1), waits and goes back.
    const qreal time = ms % 4000;
    const auto between = [time](qreal from, qreal to) { return std::clamp((time - from) / (to - from), 0.0, 1.0); };
    const QEasingCurve ease(QEasingCurve::InOutCubic);
    const qreal there = ease.valueForProgress(between(200, 1000)) - ease.valueForProgress(between(3300, 4000));
    const qreal picked = between(1000, 1150) - between(3300, 3600);
    const qreal ripple = between(1000, 1600);

    const qreal bar = 46 * unit; // the transport's, at the bottom
    const qreal sidebar = side * 0.4;
    painter.setPen(QPen(white(0.22), 1));
    painter.drawLine(QPointF(window.left(), window.bottom() - bar), QPointF(window.right(), window.bottom() - bar));
    painter.drawLine(
        QPointF(window.left() + sidebar, window.top()), QPointF(window.left() + sidebar, window.bottom() - bar));

    const QPointF play(window.center().x(), window.bottom() - bar / 2);
    disc(painter, play, 24 * unit, Qt::white);
    canvas.glyph(QStringLiteral("play_arrow"), play, 16 * unit, canvas.accent());
    canvas.glyph(QStringLiteral("skip_previous"), play - QPointF(28 * unit, 0), 16 * unit, Qt::white);
    canvas.glyph(QStringLiteral("skip_next"), play + QPointF(28 * unit, 0), 16 * unit, Qt::white);

    const qreal margin = 8 * unit;
    const qreal gap = 6 * unit;
    const qreal rowHeight = (window.height() - bar - 2 * margin - 3 * gap) / 4;
    const auto row = [&](int i) {
        return QRectF(
            window.left() + margin, window.top() + margin + i * (rowHeight + gap), sidebar - 2 * margin, rowHeight);
    };
    static const QString kRows[] = { QStringLiteral("computer"), QStringLiteral("cloud"), QStringLiteral("music_note"),
        QStringLiteral("folder") };
    for (int i = 0; i < 4; ++i)
        sourceRow(canvas, row(i), kRows[i], i, i == 1 ? picked : 0, unit);

    // The page: the logo until a source is picked, then its sign-in.
    const QRectF page(window.left() + sidebar, window.top(), window.width() - sidebar, window.height() - bar);
    painter.save();
    painter.setOpacity(painter.opacity() * (1 - picked));
    canvas.logo(page.center(), side * 0.2);
    painter.restore();
    painter.save();
    painter.setOpacity(painter.opacity() * picked);
    const QPointF person = page.center() - QPointF(0, 32 * unit);
    disc(painter, person, 56 * unit, white(0.9));
    canvas.glyph(QStringLiteral("person"), person, 32 * unit, canvas.accent());
    box(painter, around(page.center() + QPointF(0, 16 * unit), page.width() * 0.5, 7 * unit), 3.5 * unit, white(0.75));
    const QRectF button = around(page.center() + QPointF(0, 46 * unit), page.width() * 0.6, 28 * unit);
    box(painter, button, 8 * unit, canvas.accent());
    box(painter, around(button.center(), button.width() * 0.45, 6 * unit), 3 * unit, Qt::white);
    painter.restore();

    const QPointF target(row(1).left() + row(1).width() * 0.72, row(1).center().y() + 4 * unit);
    const QPointF tip = target + (1 - there) * QPointF(side * 0.28, side * 0.3);
    if (ripple > 0 && ripple < 1)
        disc(painter, target, side * 0.2 * (0.3 + 0.7 * ripple), Qt::NoBrush,
            QPen(white(0.9 * (1 - ripple)), 2.5 * unit));
    static const QPolygonF kPointer(
        { { 0, 0 }, { 0, 17 }, { 4, 13.4 }, { 6.8, 19.6 }, { 9.4, 18.4 }, { 6.7, 12.4 }, { 12, 12 } });
    painter.translate(tip);
    painter.scale(1.5 * unit, 1.5 * unit);
    painter.setBrush(Qt::white);
    painter.setPen(QPen(QColor(0, 0, 0, 150), 1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPolygon(kPointer);
}

} // namespace

void paintArt(QPainter& painter, const QString& art, qreal side, qint64 ms, const ArtContext& context)
{
    const Canvas canvas { painter, context };
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    if (art == QLatin1String("logo"))
        paintLogo(canvas, side, ms);
    else if (art == QLatin1String("sources"))
        paintSources(canvas, side, ms);
    else if (art == QLatin1String("wave"))
        paintWave(canvas, side, ms);
    else if (art == QLatin1String("offline"))
        paintOffline(canvas, side, ms);
    else if (art == QLatin1String("start") && context.device == Device::Phone)
        paintStartOnPhone(canvas, side, ms);
    else if (art == QLatin1String("start"))
        paintStart(canvas, side, ms);
    painter.restore();
}

} // namespace Intro
