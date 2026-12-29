#pragma once

#include "CalibrationSignal.h"

namespace WebRemote {

class CalibrationTuning {
public:
    // Above 100 the sound still fits without clipping at mpv's maximum.
    static constexpr int maxVolume = 130;

    struct Speaker {
        int volume;
        double correctionMs = 0;
        bool hasCorrection = false;
        bool levelMatched = false;
        bool delayConfirmed = false;
        bool heard = false;
        bool givenUp = false;
        double spreadMs = 0;
        double levelDb = 0;
        double signalDb = 0;
    };

    CalibrationTuning(qsizetype speakers, int volume, double minCorrectionMs, double maxCorrectionMs);
    void update(const CalibrationSignal::Detection& detection);
    const QList<Speaker>& speakers() const { return speakers_; }
    bool finished() const;
    // How much of all there is to do is done, from 0 to 1. It can go back.
    double settled() const;
    bool unsteady(qsizetype speaker) const;
    QList<std::optional<int>> trims() const;
    // What the trims come to as it stands, the unheard ones included: how
    // loud each is played now against the loudest.
    QList<int> levels() const;
    QList<qsizetype> quiet() const;
    bool clipped() const { return clipped_; }

private:
    struct Level {
        double db;
        double signalDb;
    };
    struct History {
        QList<Level> levels;
        QList<double> delays;
        std::optional<Level> level;
        // The last one that counted, and at which volume: what to go by when
        // a later one is lost.
        std::optional<Level> known;
        int knownVolume = 0;
        int missedAtMaximum = 0;
        bool doubted = false;
        // A single measurement can be lost to a noise, even after confirming.
        int missedDelayConfirmations = 0;
    };

    void updateDelay(qsizetype index, std::optional<double> relativeMs, bool steady);

    QList<Speaker> speakers_;
    QList<History> history_;
    double minCorrectionMs_;
    double maxCorrectionMs_;
    std::optional<double> referenceMs_; // the player's lateness, when last heard
    bool referenceSteady_ = false; // and whether that was just now, for sure
    std::optional<double> clipCeiling_;
    bool clipped_ = false;
};

} // namespace WebRemote
