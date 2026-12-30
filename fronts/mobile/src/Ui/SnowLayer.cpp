#include "SnowLayer.h"

#include <QSGGeometryNode>
#include <QSGVertexColorMaterial>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace Ui {

namespace {

using Vertex = QSGGeometry::ColoredPoint2D;

constexpr int kSides = 10;
// The rim that stands in for antialiasing, px.
constexpr qreal kFeather = 0.8;

Vertex vertex(const QPointF& at, const QColor& color, qreal opacity)
{
    // The material wants its colors multiplied by their alpha.
    const auto channel = [opacity](int value) { return uchar(std::lround(value * opacity)); };
    Vertex vertex;
    vertex.set(float(at.x()), float(at.y()), channel(color.red()), channel(color.green()), channel(color.blue()),
        channel(255));
    return vertex;
}

void addQuad(QList<Vertex>& to, const Vertex& a, const Vertex& b, const Vertex& c, const Vertex& d)
{
    to << a << b << c << b << d << c;
}

void addDisc(QList<Vertex>& to, const Holiday::Snowfall::Flake& flake)
{
    static const auto directions = []() {
        std::array<QPointF, kSides + 1> around;
        for (int i = 0; i <= kSides; ++i) {
            const qreal angle = 2 * std::numbers::pi * i / kSides;
            around[i] = QPointF(std::cos(angle), std::sin(angle));
        }
        return around;
    }();
    const QColor& color = Holiday::kSnowTop;
    const qreal inside = flake.radius * Holiday::Snowfall::kSolid;
    const qreal outside = flake.radius * Holiday::Snowfall::kSoft;
    const Vertex center = vertex(flake.center, color, flake.opacity);
    for (int i = 0; i < kSides; ++i) {
        const Vertex from = vertex(flake.center + directions[i] * inside, color, flake.opacity);
        const Vertex to_ = vertex(flake.center + directions[i + 1] * inside, color, flake.opacity);
        to << center << from << to_;
        addQuad(to, from, to_, vertex(flake.center + directions[i] * outside, color, 0),
            vertex(flake.center + directions[i + 1] * outside, color, 0));
    }
}

void addDrift(QList<Vertex>& to, const QList<Holiday::Snowfall::Column>& drift)
{
    using Holiday::kSnowBottom;
    using Holiday::kSnowTop;
    for (qsizetype i = 1; i < drift.size(); ++i) {
        const auto& left = drift[i - 1];
        const auto& right = drift[i];
        // One band of it between two heights, `from` and `to` each side.
        const auto band = [&](qreal leftFrom, qreal rightFrom, const QColor& color, qreal opacity, qreal leftTo,
                              qreal rightTo, const QColor& toColor, qreal toOpacity) {
            addQuad(to, vertex({ left.x, leftFrom }, color, opacity), vertex({ right.x, rightFrom }, color, opacity),
                vertex({ left.x, leftTo }, toColor, toOpacity), vertex({ right.x, rightTo }, toColor, toOpacity));
        };
        band(left.top - kFeather, right.top - kFeather, kSnowTop, 0, left.top, right.top, kSnowTop, 1);
        band(left.top, right.top, kSnowTop, 1, left.edge, right.edge, kSnowBottom, 1);
        // Solid for the first half of what hangs down, then dissolving.
        const qreal leftHalf = (left.edge + left.bottom) / 2;
        const qreal rightHalf = (right.edge + right.bottom) / 2;
        band(left.edge, right.edge, kSnowBottom, 1, leftHalf, rightHalf, kSnowBottom, 0.85);
        band(leftHalf, rightHalf, kSnowBottom, 0.85, left.bottom + kFeather, right.bottom + kFeather, kSnowBottom, 0);
    }
}

} // namespace

SnowLayer::SnowLayer(QQuickItem* parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents);
}

void SnowLayer::setSnow(Holiday::Snow* snow)
{
    if (snow == snow_)
        return;
    if (snow_)
        disconnect(snow_, nullptr, this, nullptr);
    snow_ = snow;
    if (snow_)
        connect(snow_, &Holiday::Snow::changed, this, &QQuickItem::update);
    emit snowChanged();
    update();
}

QSGNode* SnowLayer::updatePaintNode(QSGNode* old, UpdatePaintNodeData*)
{
    QList<Vertex> vertices;
    if (snow_) {
        const Holiday::Snowfall& snowfall = snow_->snowfall();
        if (front_) {
            addDrift(vertices, snowfall.drift());
            for (const auto& flake : snowfall.powder())
                addDisc(vertices, flake);
        }
        for (const auto& flake : front_ ? snowfall.avalanche() : snowfall.falling())
            addDisc(vertices, flake);
    }
    if (vertices.isEmpty()) {
        delete old;
        return nullptr;
    }
    auto* node = static_cast<QSGGeometryNode*>(old);
    if (!node) {
        node = new QSGGeometryNode;
        auto* geometry = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), 0);
        geometry->setDrawingMode(QSGGeometry::DrawTriangles);
        geometry->setVertexDataPattern(QSGGeometry::StreamPattern);
        node->setGeometry(geometry);
        node->setFlag(QSGNode::OwnsGeometry);
        auto* material = new QSGVertexColorMaterial;
        material->setFlag(QSGMaterial::Blending);
        node->setMaterial(material);
        node->setFlag(QSGNode::OwnsMaterial);
    }
    node->geometry()->allocate(int(vertices.size()));
    std::copy(vertices.cbegin(), vertices.cend(), node->geometry()->vertexDataAsColoredPoint2D());
    node->markDirty(QSGNode::DirtyGeometry);
    return node;
}

} // namespace Ui
