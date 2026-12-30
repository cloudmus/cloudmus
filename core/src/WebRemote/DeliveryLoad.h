#pragma once

#include <QtGlobal>

#include <chrono>
#include <deque>
#include <optional>

namespace WebRemote {

// What a guest's page says of its last request for sound (docs/web-remote.md).
struct DeliveryReport {
    std::optional<int> tookMs; // these three come together or not at all
    qint64 gotFrames = 0;
    qint64 bytes = 0;
    int bufferMs = 0;
    qint64 misses = 0; // times the sound broke off once it was playing, a running count
};

// How busy the network is with the sound of one guest, by its page's reports.
// Measured there: the system takes a reply off the server's hands long before
// it has arrived.
class DeliveryLoad {
public:
    using Clock = std::chrono::steady_clock;

    static constexpr std::chrono::seconds window { 10 };
    // The share of the time the sound takes to arrive: from here on a guest is
    // about to lose it. Two bounds, so that it doesn't flicker.
    static constexpr int strainedEnterPercent = 70;
    static constexpr int strainedLeavePercent = 60;
    // It has to last: at every start a lot is fetched at once.
    static constexpr std::chrono::seconds strainedAfter { 3 };

    struct State {
        int percent;
        double mbps;
        bool losing; // the sound broke off
        bool overloaded; // the network doesn't keep up
        int bufferMs;
        qint64 missed;
        bool strained() const { return losing || overloaded; }
        bool operator==(const State&) const = default;
    };

    void report(const DeliveryReport& report, Clock::time_point time);
    std::optional<State> state(Clock::time_point time); // none: nothing reported in the window

private:
    struct Delivery {
        Clock::time_point time;
        int tookMs;
        qint64 gotFrames;
        qint64 bytes;
    };
    struct Loss {
        Clock::time_point time;
        qint64 count;
    };

    void prune(Clock::time_point time);
    int computePercent() const;
    void updateStrain(int percent, Clock::time_point time);

    std::deque<Delivery> deliveries_;
    std::deque<Loss> losses_;
    std::optional<Clock::time_point> lastReportTime_;
    std::optional<qint64> lastMisses_;
    int bufferMs_ = 0;
    bool highLoad_ = false;
    std::optional<Clock::time_point> highSince_;
};

} // namespace WebRemote
