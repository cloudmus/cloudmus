#include "Animation.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

#include <thorvg.h>

namespace Lottie {
namespace {

constexpr int kMaxPixels = 2048;
constexpr int kMaxTimeline = 60 * 60 * 6;
constexpr int kMaxCoordinate = 2048;
// Far above what a slide takes (an app window full of rows: a few hundred, 7
// deep), and still no strain for the native loader, which recurses.
constexpr int kMaxShapes = 4096;
constexpr int kMaxDepth = 16;

// The native loader assumes several array lengths and value types are correct.
// Check the shape-only format before the JSON reaches it.
bool number(const QJsonValue& value, double low, double high)
{
    const double n = value.toDouble(high + 1);
    return n >= low && n <= high;
}

bool integer(const QJsonValue& value, int low, int high)
{
    return value.toInt(low - 1) >= low && value.toInt(high + 1) <= high;
}

bool fields(const QJsonObject& object, std::initializer_list<const char*> keys)
{
    for (auto it = object.begin(); it != object.end(); ++it) {
        if (std::none_of(keys.begin(), keys.end(), [&](const char* key) { return it.key() == QLatin1StringView(key); }))
            return false;
    }
    return true;
}

bool numbers(const QJsonArray& array, qsizetype lowCount, qsizetype highCount, double low, double high)
{
    return array.size() >= lowCount && array.size() <= highCount
        && std::all_of(array.begin(), array.end(), [=](const auto& value) { return number(value, low, high); });
}

bool easing(const QJsonObject& point)
{
    const auto component = [](const QJsonValue& value, double low, double high) {
        return number(value, low, high) || numbers(value.toArray(), 1, 3, low, high);
    };
    return fields(point, { "x", "y" }) && component(point.value("x"), 0, 1) && component(point.value("y"), -2, 3);
}

template <typename Check>
bool property(const QJsonValue& value, Check check)
{
    const auto object = value.toObject();
    if (!fields(object, { "a", "k", "ix", "l" }))
        return false;
    if (object.contains("ix") && !integer(object.value("ix"), 0, 65535))
        return false;
    const auto key = object.value("k");
    if (check(key))
        return true;

    const auto frames = key.toArray();
    if (frames.isEmpty() || frames.size() > 512)
        return false;

    float previous = -kMaxTimeline - 1;
    bool hasEnd = false;
    for (const auto& entry : frames) {
        const auto frame = entry.toObject();
        const auto time = frame.value("t");
        const auto frameNumber = static_cast<float>(time.toDouble());
        if (!fields(frame, { "t", "s", "e", "i", "o", "h", "ti", "to" }) || !number(time, -kMaxTimeline, kMaxTimeline)
            || frameNumber <= previous || (frame.contains("s") ? !check(frame.value("s")) : !hasEnd)
            || (frame.contains("h") && !integer(frame.value("h"), 0, 1))) {
            return false;
        }
        if (frame.contains("i") || frame.contains("o")) {
            if (!easing(frame.value("i").toObject()) || !easing(frame.value("o").toObject()))
                return false;
        }
        for (const auto key : { "ti", "to" }) {
            if (frame.contains(key) && !numbers(frame.value(key).toArray(), 2, 3, -kMaxCoordinate, kMaxCoordinate))
                return false;
        }
        previous = frameNumber;
        hasEnd = frame.contains("e");
        if (hasEnd && !check(frame.value("e")))
            return false;
    }
    return true;
}

bool scalar(const QJsonValue& value, double low, double high)
{
    return property(value,
        [=](const auto& sample) { return number(sample, low, high) || numbers(sample.toArray(), 1, 1, low, high); });
}

bool vector(const QJsonValue& value, double low = -kMaxCoordinate, double high = kMaxCoordinate)
{
    return property(value, [=](const auto& sample) { return numbers(sample.toArray(), 2, 3, low, high); });
}

bool path(const QJsonValue& value)
{
    const auto keys = value.toObject().value("k").toArray();
    if (!keys.isEmpty() && !keys.first().toObject().contains("t"))
        return false;
    return property(value, [](const QJsonValue& sample) {
        const auto wrapped = sample.toArray();
        const auto object = wrapped.size() == 1 ? wrapped.first().toObject() : sample.toObject();
        const auto points = object.value("v").toArray();
        if (!fields(object, { "v", "i", "o", "c" }) || !object.value("c").isBool() || points.isEmpty()
            || points.size() > 1024) {
            return false;
        }
        for (const auto key : { "v", "i", "o" }) {
            const auto coordinates = object.value(key).toArray();
            if (coordinates.size() != points.size()
                || !std::all_of(coordinates.begin(), coordinates.end(), [](const auto& point) {
                       return numbers(point.toArray(), 2, 2, -kMaxCoordinate, kMaxCoordinate);
                   })) {
                return false;
            }
        }
        return true;
    });
}

bool gradient(const QJsonValue& value)
{
    const auto object = value.toObject();
    const auto countValue = object.value("p");
    if (!fields(object, { "p", "k" }) || !integer(countValue, 2, 32))
        return false;

    const auto count = countValue.toInt();
    qsizetype stopCount = 0;
    return property(object.value("k"), [&](const QJsonValue& sample) {
        const auto stops = sample.toArray();
        if (!numbers(stops, 4 * count, 4 * count + 64, 0, 1) || stops.size() % 2 != 0)
            return false;
        const auto offset = [&](qsizetype index) { return static_cast<float>(stops.at(index).toDouble()); };
        const auto increasing = [&](qsizetype start, qsizetype end, qsizetype stride) {
            for (auto i = start + stride; i < end; i += stride) {
                if (offset(i - stride) >= offset(i))
                    return false;
            }
            return true;
        };
        // ThorVG interpolates the merged colour and opacity stops by index.
        qsizetype mergedCount = stops.size() / 2 - count;
        for (qsizetype opacity = 4 * count; opacity < stops.size(); opacity += 2) {
            for (qsizetype colour = 0; colour < 4 * count; colour += 4) {
                if (offset(opacity) == offset(colour))
                    --mergedCount;
            }
        }
        if ((stopCount && stopCount != mergedCount) || !increasing(0, 4 * count, 4)
            || !increasing(4 * count, stops.size(), 2))
            return false;
        stopCount = mergedCount;
        return true;
    });
}

bool transform(const QJsonObject& object)
{
    if (!fields(object, { "ty", "nm", "mn", "hd", "a", "p", "s", "r", "o", "sk", "sa" })
        || (object.contains("nm") && !object.value("nm").isString())
        || (object.contains("hd") && !object.value("hd").isBool()))
        return false;

    for (const auto key : { "a", "p" }) {
        if (object.contains(key) && !vector(object.value(key)))
            return false;
    }
    return (!object.contains("s") || vector(object.value("s"), -200, 200))
        && (!object.contains("r") || scalar(object.value("r"), -3600, 3600))
        && (!object.contains("o") || scalar(object.value("o"), 0, 100))
        && (!object.contains("sk") || scalar(object.value("sk"), -45, 45))
        && (!object.contains("sa") || scalar(object.value("sa"), -360, 360));
}

bool shapes(const QJsonValue& value, int depth, int& remaining)
{
    if (!value.isArray() || depth > kMaxDepth)
        return false;

    bool hasTransform = false;
    for (const auto& entry : value.toArray()) {
        if (--remaining < 0)
            return false;
        auto object = entry.toObject();
        const auto type = object.take("ty").toString();
        for (const auto key : { "nm", "mn", "cl", "ln" }) {
            if (object.contains(key) && !object.take(key).isString())
                return false;
        }
        if (object.contains("hd") && !object.take("hd").isBool())
            return false;
        // Bodymovin metadata; ThorVG does not read it for these shape types.
        for (const auto key : { "ix", "ind", "np", "cix", "bm" }) {
            if (object.contains(key) && !integer(object.take(key), 0, key == QLatin1StringView("bm") ? 0 : 65535))
                return false;
        }
        if (type == "gr") {
            if (!fields(object, { "it" }) || !shapes(object.value("it"), depth + 1, remaining))
                return false;
        } else if (type == "tr") {
            if (std::exchange(hasTransform, true) || !transform(object))
                return false;
        } else if (type == "sh") {
            if (!fields(object, { "ks", "d" }) || !path(object.value("ks")))
                return false;
        } else if (type == "rc" || type == "el") {
            if (!fields(object, { "p", "s", "r", "d" }) || !vector(object.value("p"))
                || !vector(object.value("s"), 0, kMaxCoordinate)
                || (object.contains("r") && !scalar(object.value("r"), 0, 360)))
                return false;
        } else if (type == "fl" || type == "st") {
            const auto color = [](const auto& sample) { return numbers(sample.toArray(), 3, 4, 0, 1); };
            if (!fields(object, { "c", "o", "r", "w", "lc", "lj", "ml", "fillEnabled" })
                || !property(object.value("c"), color) || !scalar(object.value("o"), 0, 100)
                || (type == "st" && !scalar(object.value("w"), 0, 360)))
                return false;
        } else if (type == "gf") {
            if (!fields(object, { "t", "o", "r", "g", "s", "e", "h", "a" }) || !integer(object.value("t"), 1, 2)
                || !gradient(object.value("g")) || !vector(object.value("s")) || !vector(object.value("e"))
                || !scalar(object.value("o"), 0, 100) || (object.contains("h") && !scalar(object.value("h"), -99, 99))
                || (object.contains("a") && !scalar(object.value("a"), -360, 360)))
                return false;
        } else if (type == "tm") {
            if (!fields(object, { "s", "e", "o", "m" }) || !scalar(object.value("s"), 0, 100)
                || !scalar(object.value("e"), 0, 100) || !scalar(object.value("o"), -3600, 3600))
                return false;
        } else {
            return false;
        }

        for (const auto key : { "d", "lc", "lj", "m" }) {
            if (object.contains(key) && !integer(object.value(key), 1, 3))
                return false;
        }
        if ((type == "fl" || type == "gf") && object.contains("r") && !integer(object.value("r"), 1, 2))
            return false;
        if (object.contains("ml") && !number(object.value("ml"), 0, 10))
            return false;
        if (object.contains("fillEnabled") && !object.value("fillEnabled").isBool())
            return false;
    }
    return true;
}

bool safeStrings(const QJsonValue& value, int depth = 0)
{
    if (depth > 32)
        return false;
    const auto nested = [depth](const auto& child) { return safeStrings(child, depth + 1); };
    // The loader uses C strings and scans raw shape objects for their type.
    if (value.isString()) {
        const auto str = value.toString();
        return !str.contains(u'\0') && !str.contains(u'{') && !str.contains(u'}') && str != QLatin1StringView("ty");
    }
    if (value.isArray()) {
        const auto array = value.toArray();
        return std::all_of(array.begin(), array.end(), nested);
    }
    if (value.isObject()) {
        const auto object = value.toObject();
        return std::all_of(object.begin(), object.end(), nested);
    }
    return true;
}

bool valid(const QJsonObject& root)
{
    const auto layers = root.value("layers").toArray();
    if (!fields(root, { "v", "fr", "ip", "op", "w", "h", "nm", "ddd", "assets", "layers", "markers", "meta" })
        || root.value("fr").toDouble() != 60 || root.value("ip").toDouble(-1) != 0 || root.value("w").toDouble() != 360
        || root.value("h").toDouble() != 360 || !number(root.value("op"), 1, kMaxTimeline) || layers.isEmpty()
        || layers.size() > 32) {
        return false;
    }
    for (const auto key : { "assets", "markers" }) {
        if (root.contains(key) && (!root.value(key).isArray() || !root.value(key).toArray().isEmpty()))
            return false;
    }
    for (const auto key : { "v", "nm" }) {
        if (root.contains(key) && !root.value(key).isString())
            return false;
    }

    int remaining = kMaxShapes;
    for (const auto& entry : layers) {
        const auto layer = entry.toObject();
        if (!fields(layer,
                { "ty", "ddd", "ind", "nm", "sr", "ks", "ao", "shapes", "ip", "op", "st", "bm", "masksProperties",
                    "hasMask", "hd" })
            || !integer(layer.value("ty"), 4, 4) || !layer.value("ks").isObject()
            || !transform(layer.value("ks").toObject()) || !shapes(layer.value("shapes"), 0, remaining)
            || !number(layer.value("ip"), -kMaxTimeline, kMaxTimeline)
            || !number(layer.value("op"), layer.value("ip").toDouble(), kMaxTimeline))
            return false;

        for (const auto key : { "ddd", "bm", "ao" }) {
            if (layer.contains(key) && !integer(layer.value(key), 0, 0))
                return false;
        }
        if ((layer.contains("ind") && !integer(layer.value("ind"), 0, 65535))
            || (layer.contains("st") && !number(layer.value("st"), -kMaxTimeline, kMaxTimeline))
            || (layer.contains("sr") && !number(layer.value("sr"), 1.0 / 16, 16))
            || (layer.contains("nm") && !layer.value("nm").isString())
            || (layer.contains("hd") && !layer.value("hd").isBool()))
            return false;

        const auto masks = layer.value("masksProperties").toArray();
        if (layer.contains("masksProperties") && (!layer.value("masksProperties").isArray() || masks.size() > 4))
            return false;
        for (const auto& value : masks) {
            const auto mask = value.toObject();
            if (!fields(mask, { "mode", "pt", "o", "x", "inv", "nm" }) || mask.value("mode").toString() != "a"
                || (mask.contains("inv") && mask.value("inv") != QJsonValue(false)) || !path(mask.value("pt"))
                || !scalar(mask.value("o"), 0, 100) || (mask.contains("x") && !scalar(mask.value("x"), 0, 0)))
                return false;
        }
    }
    return safeStrings(root);
}

// ThorVG 0.15 has process-wide loader and renderer state even with zero worker
// threads. Serialize calls across instances, including init and destruction.
QBasicMutex engineMutex;

} // namespace

struct Animation::Impl {
    bool initialized = false;
    bool attached = false;
    qint64 duration = 0;
    QImage::Format format;
    QImage target;
    std::unique_ptr<tvg::Animation> animation;
    std::unique_ptr<tvg::SwCanvas> canvas;

    ~Impl()
    {
        QMutexLocker lock(&engineMutex);
        canvas.reset();
        animation.reset();
        if (initialized)
            tvg::Initializer::term(tvg::CanvasEngine::Sw);
    }
};

Animation::Animation() = default;
Animation::~Animation() = default;
Animation::Animation(Animation&&) noexcept = default;
Animation& Animation::operator=(Animation&&) noexcept = default;

Animation::Animation(const QByteArray& json, QImage::Format format)
{
    if (json.size() > kMaxBytes)
        return;
    const auto document = QJsonDocument::fromJson(json);
    if (!document.isObject() || !valid(document.object()))
        return;

    // Serialize Qt's checked DOM so duplicate keys and escape sequences are
    // interpreted identically by validation and by the native loader.
    const auto checked = document.toJson(QJsonDocument::Compact);
    auto impl = std::make_unique<Impl>();
    impl->format = format;
    QMutexLocker lock(&engineMutex);
    impl->initialized = tvg::Initializer::init(tvg::CanvasEngine::Sw, 0) == tvg::Result::Success;
    if (!impl->initialized)
        return;
    impl->animation = tvg::Animation::gen();
    if (impl->animation->picture()->load(checked.constData(), checked.size(), "lottie", true) != tvg::Result::Success)
        return;
    impl->canvas = tvg::SwCanvas::gen();
    if (!impl->canvas)
        return;
    impl->duration = qRound64(impl->animation->duration() * 1000.0);
    if (impl->duration > 0)
        m_impl = std::move(impl);
}

bool Animation::isNull() const { return !m_impl; }

qint64 Animation::durationMs() const { return m_impl ? m_impl->duration : 0; }

QImage Animation::frame(qint64 ms, int pixels)
{
    if (!m_impl || pixels <= 0 || pixels > kMaxPixels)
        return { };

    QMutexLocker lock(&engineMutex);
    auto& impl = *m_impl;
    auto& canvas = *impl.canvas;
    auto& animation = *impl.animation;
    const bool resized = impl.target.width() != pixels;
    if (resized || !impl.target.isDetached()) {
        QImage image(pixels, pixels, impl.format);
        if (image.isNull()
            || canvas.target(reinterpret_cast<uint32_t*>(image.bits()), image.bytesPerLine() / 4, pixels, pixels,
                   impl.format == QImage::Format_RGBA8888_Premultiplied ? tvg::SwCanvas::ABGR8888
                                                                        : tvg::SwCanvas::ARGB8888)
                != tvg::Result::Success) {
            return { };
        }
        impl.target = std::move(image);
    }

    const auto offset = ms % impl.duration;
    const auto time = offset < 0 ? offset + impl.duration : offset;
    const auto total = animation.totalFrame();
    const auto sample = std::min(static_cast<float>(time * double(total) / impl.duration), std::nextafter(total, 0.0f));
    const auto seek = animation.frame(sample);
    if (seek != tvg::Result::Success && seek != tvg::Result::InsufficientCondition)
        return { };

    if (resized && animation.picture()->size(pixels, pixels) != tvg::Result::Success)
        return { };
    if (!impl.attached) {
        // The picture is refcounted by both the animation and the canvas.
        const auto pushed = canvas.push(std::unique_ptr<tvg::Paint>(animation.picture()));
        impl.attached = true;
        if (pushed != tvg::Result::Success)
            return { };
    } else if (canvas.update() != tvg::Result::Success) {
        return { };
    }
    const auto drawn = canvas.draw();
    if (canvas.sync() != tvg::Result::Success)
        return { };
    if (drawn == tvg::Result::InsufficientCondition)
        impl.target.fill(Qt::transparent);
    else if (drawn != tvg::Result::Success)
        return { };
    return impl.target;
}

} // namespace Lottie
