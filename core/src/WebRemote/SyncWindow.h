#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>

#include <optional>
#include <vector>

#include "HiddenCode.h"
#include "HiddenCodeSearch.h"
#include "PlayedPace.h"

namespace WebRemote {

// What can be tried out without building anew: a debug folder's tuning.json,
// and cloudmus-sync-lab's arguments.
struct SyncTuning {
    // Of the codes against the music. Not heard at -17, clearly heard at -8.
    double levelDb = -17;
    // So much is listened to at a time, and from the start of one to the next.
    double seconds = 30;
    double everySeconds = 60;
    // Where the music is looked for before the codes are looked for near it.
    double arrivalSeconds = 0.5;
    // A smaller error is let be, one over `trusted` has to be found twice in
    // the same place, give or take `agree`, and one over the largest isn't true.
    double smallestMs = 1.5;
    double trustedMs = 6;
    // One heard so clearly is believed at once further out: so far as a page
    // makes up for without a gap.
    double clear = 15;
    double clearMs = 25;
    // (an old phone's Bluetooth drifts by some 5 ms from one to the next).
    double agreeMs = 8;
    // Far off, two may differ by such a part, as an old phone's do: it's brought
    // about to its place, and what is left is put right by the next.
    double agreePart = 0.25;
    double largestMs = 600;
    // What the owner sets by hand is kept up to so far off the player: more is
    // heard as an echo, which nobody wants.
    double byEarMs = 40;
    // How far from the rest one is looked for that nobody has made out yet: it
    // came without a correction, or with an old one. Its music tells the place
    // when it's so clear, and then its code whether it's the one.
    double farSeconds = 0.5;
    double farSure = 10;
    // Without it all is measured, saved and logged, and nothing changed.
    bool correct = true;
    HiddenCodeSearch::Options search;

    enum class Verdict {
        InStep,
        Off,
        Doubtful // to be listened to again
    };
    // `before`: how far off it was found the last time, if that was doubtful.
    Verdict judge(double offMs, double certainty, std::optional<double> before) const;
    // Whether a speaker so late was set so by ear, and not out of step.
    bool byEar(double lateMs) const;

    QJsonObject toJson() const;
    // With what isn't there as it was.
    void apply(const QJsonObject& changes);
};

// A stretch of the room's sound and all that is known of what was played then,
// to find by it how far the speakers are out of step. Can be put on the disk
// whole and looked into again (cloudmus-sync-lab).
struct SyncWindow {
    struct Speaker {
        QString id; // empty: the player
        int code = 0;
        HiddenCode::Weights weights {};
        // What should be heard of it when, if it were in step.
        Pace pace;
        std::optional<double> beforeMs = std::nullopt; // against the player, last time
        double targetMs = 0; // where it belongs against the player
        bool anywhere = false; // to be looked for far off as well
    };
    struct Found {
        double lateMs = 0; // against the player
        double offMs = 0; // against where it belongs
        double certainty = 0;
        double driftPpm = 0;
        bool sure = false;
    };
    struct Result {
        std::vector<Found> speakers;
        double arrivalMs = 0; // of the music as a whole, against what was played
        double playerMs = 0; // of the player's code, the same way
        double musicOutDb = 0;
        QJsonObject toJson() const;
    };

    SyncTuning tuning;
    std::vector<float> recording; // 48 kHz
    double startMs = 0; // of the recording, by the steady clock
    qint64 musicFirst = 0;
    QByteArray music; // of the track, stereo, 16 bits
    std::vector<Speaker> speakers; // the player first

    // Takes some seconds.
    Result find() const;

    // An empty string, or what went wrong.
    QString save(const QString& directory) const;
    static std::optional<SyncWindow> load(const QString& directory);
    static bool saveJson(const QString& path, const QJsonObject& object);
    static QJsonObject loadJson(const QString& path);
};

} // namespace WebRemote
