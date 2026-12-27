#include <QTest>

#include "Animation.h"

#include <limits>
#include <thread>

namespace Tests {
namespace {

const QByteArray kSlide = R"json({
    "v":"5.7.4","fr":60,"ip":0,"op":60,"w":360,"h":360,"assets":[],
    "layers":[{
        "ty":4,"ind":1,"ip":0,"op":60,"st":0,
        "ks":{"p":{"a":1,"k":[
            {"t":0,"s":[90,180,0],"i":{"x":0.5,"y":0.5},"o":{"x":0.5,"y":0.5}},
            {"t":30,"s":[270,180,0],"i":{"x":0.5,"y":0.5},"o":{"x":0.5,"y":0.5}},
            {"t":60,"s":[90,180,0]}
        ]}},
        "shapes":[
            {"ty":"rc","p":{"a":0,"k":[0,0]},"s":{"a":0,"k":[60,60]},"r":{"a":0,"k":4}},
            {"ty":"fl","c":{"a":0,"k":[1,0.415686,0.270588,1]},"o":{"a":0,"k":100},"r":1}
        ]
    }]
})json";

} // namespace

class LottieAnimationTest : public QObject {
    Q_OBJECT

private slots:
    void drawsSharpFramesAndWraps()
    {
        Lottie::Animation animation(kSlide);
        QVERIFY(!animation.isNull());
        QCOMPARE(animation.durationMs(), 1000);

        const QColor accent(QStringLiteral("#ff6a45"));
        const auto first = animation.frame(0, 360);
        QCOMPARE(first.size(), QSize(360, 360));
        QCOMPARE(first.format(), QImage::Format_ARGB32_Premultiplied);
        QCOMPARE(first.pixelColor(90, 180), accent);
        QCOMPARE(first.pixelColor(270, 180).alpha(), 0);

        const auto middle = animation.frame(500, 360);
        QCOMPARE(middle.pixelColor(270, 180), accent);
        QCOMPARE(middle.pixelColor(90, 180).alpha(), 0);
        QVERIFY(first != middle);
        QCOMPARE(animation.frame(1000, 360), first);
        QCOMPARE(animation.frame(-500, 360), middle);
        QCOMPARE(animation.frame(std::numeric_limits<qint64>::min(), 360),
            animation.frame(std::numeric_limits<qint64>::min() % 1000 + 1000, 360));

        const auto larger = animation.frame(0, 720);
        QCOMPARE(larger.size(), QSize(720, 720));
        QCOMPARE(larger.pixelColor(180, 360), accent);
        QCOMPARE(larger.pixelColor(238, 360), accent);
        QCOMPARE(larger.pixelColor(242, 360).alpha(), 0);
        QCOMPARE(first.pixelColor(90, 180), accent);
    }

    void movesBetweenThreadsWithAnotherAnimationAlive()
    {
        Lottie::Animation animation(kSlide);
        Lottie::Animation other(kSlide);
        const auto first = other.frame(0, 180);
        QImage rendered;
        std::thread renderer([moved = std::move(animation), &rendered]() mutable { rendered = moved.frame(0, 180); });
        renderer.join();
        QVERIFY(animation.isNull());
        QVERIFY(!first.isNull());
        QCOMPARE(rendered, first);
        QCOMPARE(other.frame(0, 180), first);
    }

    void rejectsBrokenInputs()
    {
        QVERIFY(Lottie::Animation().isNull());
        QVERIFY(Lottie::Animation("not JSON").isNull());
        QVERIFY(Lottie::Animation("{}").isNull());
        QVERIFY(Lottie::Animation(QByteArray(Lottie::Animation::kMaxBytes + 1, ' ')).isNull());

        const auto rejects = [](QByteArray from, QByteArray to) {
            auto invalid = kSlide;
            invalid.replace(from, to);
            return Lottie::Animation(invalid).isNull();
        };
        QVERIFY(rejects("\"w\":360", "\"w\":999999999"));
        QVERIFY(rejects("\"ty\":4", "\"ty\":2,\"ty\":4.5"));
        QVERIFY(rejects("\"ty\":4", "\"ty\":4,\"refId\":\"external\""));
        QVERIFY(rejects("\"assets\":[]", "\"assets\":[{\"p\":\"/etc/passwd\",\"w\":60,\"h\":60}]"));
        QVERIFY(rejects("\"assets\":[]", "\"assets\":[{\"p\":\"data:image/png;base64,A\",\"e\":1}]"));
        QVERIFY(rejects("\"assets\":[]", "\"assets\":[],\"slots\":{\"external\":{}}"));
        QVERIFY(rejects("\"ty\":\"rc\"", "\"ty\":\"rp\""));
        QVERIFY(rejects("\"t\":30", "\"t\":0"));
        QVERIFY(rejects("\"a\":1,\"k\"", "\"a\":1,\"x\":\"value\",\"k\""));
        QVERIFY(rejects(
            R"("ty":"fl","c":{"a":0,"k":[1,0.415686,0.270588,1]})",
            R"("ty":"gf","t":1,"s":{"k":[0,0]},"e":{"k":[60,60]},"g":{"p":4,"k":{"k":[0,1]}})"));

        Lottie::Animation valid(kSlide);
        QVERIFY(valid.frame(0, 0).isNull());
        QVERIFY(valid.frame(0, std::numeric_limits<int>::max()).isNull());
        QVERIFY(Lottie::Animation().frame(0, 360).isNull());
    }
};

QObject* makeLottieAnimationTest() { return new LottieAnimationTest; }

} // namespace Tests

#include "LottieAnimationTest.moc"
