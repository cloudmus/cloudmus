#pragma once

#include <QImage>

#include <memory>

namespace Lottie {

class Animation {
public:
    static constexpr qsizetype kMaxBytes = 512 * 1024;

    Animation();
    explicit Animation(const QByteArray& json);
    ~Animation();

    Animation(Animation&&) noexcept;
    Animation& operator=(Animation&&) noexcept;
    Animation(const Animation&) = delete;
    Animation& operator=(const Animation&) = delete;

    bool isNull() const;
    qint64 durationMs() const;

    // Sample the loop at elapsed time ms into an ARGB32_Premultiplied square.
    // Each instance can be used from any one thread at a time.
    QImage frame(qint64 ms, int pixels);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace Lottie
