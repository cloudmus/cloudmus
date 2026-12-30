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
// The soft rim that stands in for antialiasing, px.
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
    const qreal inside = std::max(0.0, flake.radius - kFeather / 2);
    const Vertex center = vertex(flake.center, color, flake.opacity);
    for (int i = 0; i < kSides; ++i) {
        const Vertex from = vertex(flake.center + directions[i] * inside, color, flake.opacity);
        const Vertex to_ = vertex(flake.center + directions[i + 1] * inside, color, flake.opacity);
        to << center << from << to_;
        addQuad(to, from, to_, vertex(flake.center + directions[i] * (inside + kFeather), color, 0),
            vertex(flake.center + directions[i + 1] * (inside + kFeather), color, 0));
    }
}

void addDrift(QList<Vertex>& to, const QList<Holiday::Snowfall::Column>& drift)
{
    const QPointF rim(0, kFeather);
    // Under it a shadow, for it to stand out on a white cover.
    const QColor shadow(20, 35, 60);
    const QPointF fall(0, 3);
    for (qsizetype i = 1; i < drift.size(); ++i) {
        const QPointF top[] = { { drift[i - 1].x, drift[i - 1].top }, { drift[i].x, drift[i].top } };
        const QPointF bottom[] = { { drift[i - 1].x, drift[i - 1].bottom }, { drift[i].x, drift[i].bottom } };
        addQuad(to, vertex(bottom[0], shadow, 0.35), vertex(bottom[1], shadow, 0.35),
            vertex(bottom[0] + fall, shadow, 0), vertex(bottom[1] + fall, shadow, 0));
        addQuad(to, vertex(top[0] - rim, Holiday::kSnowTop, 0), vertex(top[1] - rim, Holiday::kSnowTop, 0),
            vertex(top[0], Holiday::kSnowTop, 1), vertex(top[1], Holiday::kSnowTop, 1));
        addQuad(to, vertex(top[0], Holiday::kSnowTop, 1), vertex(top[1], Holiday::kSnowTop, 1),
            vertex(bottom[0], Holiday::kSnowBottom, 1), vertex(bottom[1], Holiday::kSnowBottom, 1));
        addQuad(to, vertex(bottom[0], Holiday::kSnowBottom, 1), vertex(bottom[1], Holiday::kSnowBottom, 1),
            vertex(bottom[0] + rim, Holiday::kSnowBottom, 0), vertex(bottom[1] + rim, Holiday::kSnowBottom, 0));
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
        if (front_)
            addDrift(vertices, snowfall.drift());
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
