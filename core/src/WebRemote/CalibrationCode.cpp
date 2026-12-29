#include "CalibrationCode.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <numbers>
#include <random>

namespace WebRemote {

namespace {

using Bin = std::complex<float>;
using Bins = std::vector<Bin>;

constexpr int kFirstBin = CalibrationCode::lowestHz * CalibrationCode::periodSeconds;
constexpr int kBins = (CalibrationCode::highestHz - CalibrationCode::lowestHz) * CalibrationCode::periodSeconds;
// The strokes are made at this rate, with the band moved down to 0 Hz.
constexpr int kStrokeRate = 8000;
constexpr int kStrokeFrames = kStrokeRate * CalibrationCode::periodSeconds;
static_assert(kBins < kStrokeFrames);
constexpr int kStrokeRounds = 30;
constexpr int kPeakRounds = 12;
// Eight strokes to a period, every other one late, for the swing.
constexpr std::array kStrokes { 1.0, 0.35, 0.7, 0.45, 0.9, 0.35, 0.7, 0.6 };
constexpr double kStrokeSpacing = 0.25;
constexpr double kSwing = 0.04;
constexpr double kStrokeAttack = 0.01;
constexpr double kStrokeDecay = 0.045;
constexpr double kBrightestHz = 3500;
// A recorder's clock and the speakers' differ, by less than 100 ppm. Over a
// window half a step does no harm. The rest are for a phone catching up with
// the player, whose sound sways too much to be found otherwise.
constexpr std::array kDriftPpm { 0.0, 30.0, -30.0, 60.0, -60.0, 100.0, -100.0, 160.0, -160.0, 250.0, -250.0, 400.0, -400.0 };
constexpr double kUsualDriftPpm = 100;
constexpr double kClearPeakDb = 25; // no need to look any further
constexpr int kNoiseBins = 61;
constexpr int kKernel = 16;
constexpr int kKernelSteps = 512;
// The room's echo can be louder than the direct sound, so the first arrival
// counts that comes near the strongest and stands out of the noise.
constexpr double kReachSeconds = 0.06;
constexpr double kNearStrongest = 0.35;
constexpr double kOutOfNoise = 6;
constexpr double kSteadySeconds = 0.0015;
// A phone keeps adjusting its pace to the player's clock, so its sound sways
// by a fraction of a millisecond. That's nothing to the ear, but over a window
// it spreads the frequencies apart and hides most of the sound. So the sway is
// followed in short blocks, by how the room's response moves, and taken out.
constexpr int kBlockFrames = kStrokeRate / 2;
constexpr int kBlockStep = kStrokeRate / 8;
constexpr int kBlocks = (kStrokeFrames * CalibrationCode::windowPeriods - kBlockFrames) / kBlockStep + 1;
constexpr int kResponseBefore = kStrokeRate * 3 / 1000;
constexpr int kResponseFrames = kStrokeRate * 28 / 1000;
constexpr int kResponseBins = 500;
constexpr double kSwayStep = 1.0 / 96000;
constexpr int kSwaySteps = 144; // each way
constexpr int kSwayChange = 14; // from a block to the next at most
constexpr int kSwayRounds = 4;
constexpr int kSwayPasses = 2;

// Of any length made of small factors, by Stockham's method.
class Fourier {
public:
    explicit Fourier(int size)
        : roots_(size)
        , scratch_(size)
    {
        for (int index = 0; index < size; ++index)
            roots_[index] = Bin(std::polar(1.0, -2 * std::numbers::pi * index / size));
        for (int left = size; left > 1; left /= int(factors_.back()))
            factors_.push_back(left % 4 == 0 ? 4 : left % 5 == 0 ? 5 : left % 3 == 0 ? 3 : 2);
    }

    // The inverse isn't scaled.
    void operator()(Bins& values, bool inverse)
    {
        if (inverse)
            conjugate(values);
        const size_t total = values.size();
        size_t size = total;
        size_t stride = 1;
        for (const size_t factor : factors_) {
            const size_t part = size / factor;
            for (size_t k = 0; k < part; ++k) {
                for (size_t j = 0; j < factor; ++j) {
                    std::array<Bin, 5> weights;
                    for (size_t i = 0; i < factor; ++i)
                        weights[i] = roots_[(i * j % factor * (total / factor) + j * k * stride) % total];
                    const auto* from = values.data() + stride * k;
                    auto* to = scratch_.data() + stride * (factor * k + j);
                    std::fill_n(to, stride, Bin());
                    for (size_t i = 0; i < factor; ++i) {
                        const auto* added = from + stride * part * i;
                        const float a = weights[i].real();
                        const float b = weights[i].imag();
                        for (size_t q = 0; q < stride; ++q)
                            to[q] += Bin(added[q].real() * a - added[q].imag() * b, added[q].real() * b + added[q].imag() * a);
                    }
                }
            }
            values.swap(scratch_);
            size = part;
            stride *= factor;
        }
        if (inverse)
            conjugate(values);
    }

private:
    static void conjugate(Bins& values)
    {
        for (auto& value : values)
            value = std::conj(value);
    }

    Bins roots_;
    Bins scratch_;
    std::vector<size_t> factors_;
};

std::vector<float> strokes()
{
    std::vector<float> envelope(kStrokeFrames);
    for (int frame = 0; frame < kStrokeFrames; ++frame) {
        for (size_t stroke = 0; stroke < kStrokes.size(); ++stroke) {
            const double at = double(stroke) * kStrokeSpacing + (stroke % 2 ? kSwing : 0);
            const double since
                = std::fmod(double(frame) / kStrokeRate - at + CalibrationCode::periodSeconds, CalibrationCode::periodSeconds);
            envelope[frame] += float(kStrokes[stroke] * std::min(1.0, since / kStrokeAttack) * std::exp(-since / kStrokeDecay));
        }
    }
    return envelope;
}

double level(int bin)
{
    const double ratio = double(kFirstBin + bin) / CalibrationCode::periodSeconds / kBrightestHz;
    return std::min(1.0, ratio) / std::sqrt(ratio);
}

struct FirstArrival {
    double frame;
    double peakDb;
};

FirstArrival firstArrival(const std::vector<float>& response)
{
    const int count = int(response.size());
    auto sorted = response;
    std::nth_element(sorted.begin(), sorted.begin() + count / 2, sorted.end());
    const double usual = std::max(double(sorted[count / 2]), 1e-30);
    const int top = int(std::max_element(response.begin(), response.end()) - response.begin());
    const auto at = [&](int frame) { return double(response[(frame + count) % count]); };
    int peak = top;
    if (const double floor = std::max(at(top) * kNearStrongest, usual * kOutOfNoise); at(top) > floor) {
        peak = top - int(kReachSeconds * CalibrationCode::rate);
        while (at(peak) < floor)
            ++peak;
        const int end = peak + CalibrationCode::rate / 1200;
        for (int next = peak + 1; next < end; ++next) {
            if (at(next) > at(peak))
                peak = next;
        }
    }
    const double curvature = 2 * at(peak) - at(peak - 1) - at(peak + 1);
    const double shift = curvature > 0 ? std::clamp(0.5 * (at(peak + 1) - at(peak - 1)) / curvature, -0.5, 0.5) : 0;
    return { std::fmod(peak + shift + count, count), 20 * std::log10(at(top) / usual) };
}

using Sway = std::array<double, kBlocks>; // in seconds, around its mean

double swayAt(const Sway& sway, double seconds)
{
    const double block = (seconds * kStrokeRate - kBlockFrames / 2.0) / kBlockStep;
    const double place = std::clamp(block, 0.0, kBlocks - 1.0);
    const int before = std::min(int(place), kBlocks - 2);
    return sway[before] + (sway[before + 1] - sway[before]) * (place - before);
}

// Both sounds are complex, with the band moved down to 0 Hz; the reference is
// as late as the recording's first arrival.
Sway follow(const Bins& recording, const Bins& reference)
{
    std::array<Bins, kBlocks> blocks;
    Fourier fourier(kResponseBins);
    int loudest = 0;
    double most = 0;
    // Apart, with room around them, so that the compiler can take many at once.
    std::vector<float> real(recording.size() + 2 * kResponseFrames);
    std::vector<float> imaginary(real.size());
    for (size_t frame = 0; frame < recording.size(); ++frame) {
        real[kResponseFrames + frame] = recording[frame].real();
        imaginary[kResponseFrames + frame] = recording[frame].imag();
    }
    for (int block = 0; block < kBlocks; ++block) {
        const int start = block * kBlockStep;
        std::array<float, kResponseFrames> reals {};
        std::array<float, kResponseFrames> imaginaries {};
        for (int frame = 0; frame < kBlockFrames; ++frame) {
            const double window = 0.5 - 0.5 * std::cos(2 * std::numbers::pi * (frame + 0.5) / kBlockFrames);
            const auto played = reference[(start + frame) % kStrokeFrames] * float(window);
            const float a = played.real();
            const float b = played.imag();
            const float* x = real.data() + kResponseFrames - kResponseBefore + start + frame;
            const float* y = imaginary.data() + kResponseFrames - kResponseBefore + start + frame;
            for (int late = 0; late < kResponseFrames; ++late) {
                reals[late] += x[late] * a + y[late] * b;
                imaginaries[late] += y[late] * a - x[late] * b;
            }
        }
        auto& response = blocks[block];
        response.resize(kResponseBins);
        double power = 0;
        for (int late = 0; late < kResponseFrames; ++late) {
            response[late] = { reals[late], imaginaries[late] };
            power += std::norm(response[late]);
        }
        if (power > most) {
            most = power;
            loudest = block;
        }
        fourier(response, false);
    }

    constexpr int kShifts = 2 * kSwaySteps + 1;
    const auto turn = [](int bin, double seconds) {
        const double hz = CalibrationCode::lowestHz + double(bin) * kStrokeRate / kResponseBins;
        return Bin(std::polar(1.0, 2 * std::numbers::pi * hz * seconds));
    };
    static const Bins turns = [&] {
        Bins values;
        for (int bin = 0; bin < kResponseBins; ++bin) {
            for (int shift = -kSwaySteps; shift <= kSwaySteps; ++shift)
                values.push_back(turn(bin, shift * kSwayStep));
        }
        return values;
    }();
    Bins pattern = blocks[loudest];
    std::array<int, kBlocks> path {};
    for (int round = 0; round < kSwayRounds; ++round) {
        // The likeliest way through all the blocks, without leaps.
        std::array<std::array<int, kShifts>, kBlocks> came {};
        std::vector<double> scores(kShifts);
        for (int block = 0; block < kBlocks; ++block) {
            std::vector<float> alike(kShifts);
            for (int bin = 0; bin < kResponseBins; ++bin) {
                const Bin value = blocks[block][bin] * std::conj(pattern[bin]);
                const float real = value.real();
                const float imaginary = value.imag();
                const auto* turned = turns.data() + size_t(bin) * kShifts;
                for (int shift = 0; shift < kShifts; ++shift)
                    alike[shift] += real * turned[shift].real() - imaginary * turned[shift].imag();
            }
            std::vector<double> sums(alike.begin(), alike.end());
            for (int shift = 0; block && shift < kShifts; ++shift) {
                int from = shift;
                for (int other = std::max(0, shift - kSwayChange); other <= std::min(kShifts - 1, shift + kSwayChange); ++other) {
                    if (scores[other] > scores[from])
                        from = other;
                }
                came[block][shift] = from;
                sums[shift] += scores[from];
            }
            scores = std::move(sums);
        }
        int shift = int(std::max_element(scores.begin(), scores.end()) - scores.begin());
        for (int block = kBlocks - 1; block >= 0; --block) {
            path[block] = shift - kSwaySteps;
            shift = came[block][shift];
        }
        pattern.assign(kResponseBins, {});
        for (int block = 0; block < kBlocks; ++block) {
            for (int bin = 0; bin < kResponseBins; ++bin)
                pattern[bin] += blocks[block][bin] * turn(bin, path[block] * kSwayStep);
        }
    }

    Sway sway;
    double mean = 0;
    for (const int steps : path)
        mean += steps * kSwayStep / kBlocks;
    for (int block = 0; block < kBlocks; ++block)
        sway[block] = path[block] * kSwayStep - mean;
    return sway;
}

// Between its samples: the recorder has a rate and a clock of its own.
class Resampler {
public:
    Resampler()
        : weights_(size_t(kKernel) * (kKernelSteps + 1))
    {
        for (int step = 0; step <= kKernelSteps; ++step) {
            for (int tap = 0; tap < kKernel; ++tap) {
                const double x = tap - (kKernel / 2 - 1) - double(step) / kKernelSteps;
                const double angle = std::numbers::pi * x;
                const double window = 0.5 + 0.5 * std::cos(angle / (kKernel / 2));
                weights_[size_t(step) * kKernel + tap] = float(std::abs(x) < 1e-9 ? 1 : window * std::sin(angle) / angle);
            }
        }
    }

    float operator()(std::span<const float> samples, double position) const
    {
        const auto whole = std::int64_t(std::floor(position));
        const auto* weights = weights_.data() + size_t(std::lround((position - double(whole)) * kKernelSteps)) * kKernel;
        const auto first = whole - (kKernel / 2 - 1);
        if (first < 0 || first + kKernel > std::int64_t(samples.size()))
            return 0;
        float value = 0;
        for (int tap = 0; tap < kKernel; ++tap)
            value += samples[size_t(first + tap)] * weights[tap];
        return value;
    }

private:
    std::vector<float> weights_;
};

} // namespace

CalibrationCode::CalibrationCode(int speakers)
    : owners_(kBins)
    , sounds_(size_t(speakers))
{
    // The standard fixes what the engine gives, unlike the distributions.
    std::mt19937 random(4242);
    std::vector<int> turn(size_t(speakers) + 1);
    for (int bin = 0; bin < kBins; ++bin) {
        const size_t place = size_t(bin) % turn.size();
        if (!place) {
            for (size_t index = 0; index < turn.size(); ++index)
                turn[index] = int(index);
            for (size_t index = turn.size() - 1; index > 0; --index)
                std::swap(turn[index], turn[random() % (index + 1)]);
        }
        owners_[bin] = turn[place];
    }

    const auto envelope = strokes();
    Fourier stroke(kStrokeFrames);
    Fourier period(periodFrames);
    for (int speaker = 0; speaker < speakers; ++speaker) {
        Bins spectrum(kStrokeFrames);
        double power = 0;
        for (int bin = 0; bin < kBins; ++bin) {
            if (owners_[bin] != speaker)
                continue;
            power += level(bin) * level(bin);
            spectrum[bin] = Bin(std::polar(level(bin), 2 * std::numbers::pi * double(random()) / 4294967296.0));
        }
        // To and fro between the wanted loudness of every moment and the
        // speaker's own frequencies, which keep their level; then only
        // against the peaks, as there's no headroom for them.
        const double highest = 0.8 * maximumPeak * std::sqrt(power / 2);
        for (int round = 0; round < kStrokeRounds + kPeakRounds; ++round) {
            Bins sound = spectrum;
            stroke(sound, true);
            for (int frame = 0; frame < kStrokeFrames; ++frame) {
                const float size = std::max(std::abs(sound[frame]), 1e-12f);
                sound[frame] *= round < kStrokeRounds ? envelope[frame] / size : std::min(1.f, float(highest) / size);
            }
            stroke(sound, false);
            for (int bin = 0; bin < kBins; ++bin) {
                if (owners_[bin] == speaker)
                    spectrum[bin] = sound[bin] * float(level(bin) / std::max(std::abs(sound[bin]), 1e-12f));
            }
        }
        Bins sound(periodFrames);
        std::copy_n(spectrum.begin(), kBins, sound.begin() + kFirstBin);
        period(sound, true);
        auto& samples = sounds_[speaker];
        samples.resize(periodFrames);
        for (int frame = 0; frame < periodFrames; ++frame)
            samples[frame] = sound[frame].real() / float(std::sqrt(power / 2));
    }
}

std::optional<std::vector<CalibrationCode::Found>> CalibrationCode::find(
    std::span<const float> recording, int recordingRate, double from) const
{
    if (recordingRate < 16000 || from < 0
        || (from + windowSeconds) * recordingRate * 1.0002 + kKernel > double(recording.size()))
        return std::nullopt;

    Fourier fourier(periodFrames);
    static const Resampler resampled;
    // What a slow microphone can't hear says nothing.
    const int bins = std::min(kBins, int(recordingRate * 0.45 * periodSeconds) - kFirstBin);

    // Two real sounds go through one transform.
    std::vector<Bins> references(sounds_.size());
    for (size_t speaker = 0; speaker < sounds_.size(); ++speaker) {
        Bins reference(sounds_[speaker].begin(), sounds_[speaker].end());
        fourier(reference, false);
        references[speaker].assign(reference.begin() + kFirstBin, reference.begin() + kFirstBin + bins);
    }

    using Parts = std::array<Bins, windowPeriods>;
    struct Heard {
        Parts periods;
        std::array<std::vector<float>, windowPeriods> noise;
    };
    struct Best {
        double score = 0;
        double drift = 0;
        Found found;
        Parts correlations;
    };
    std::vector<Best> best(sounds_.size());
    const auto responses = [&](const Bins& first, const Bins& second) {
        Bins both(periodFrames);
        for (int bin = 0; bin < bins; ++bin) {
            // As if of a real sound: the other half mirrors this one.
            const int at = kFirstBin + bin;
            both[at] = first[bin] + Bin(0, 1) * second[bin];
            both[periodFrames - at] = std::conj(first[bin]) + Bin(0, 1) * std::conj(second[bin]);
        }
        fourier(both, true);
        std::array<std::vector<float>, 2> result;
        for (auto& response : result)
            response.resize(periodFrames);
        for (int frame = 0; frame < periodFrames; ++frame) {
            result[0][frame] = std::abs(both[frame].real());
            result[1][frame] = std::abs(both[frame].imag());
        }
        return result;
    };

    const auto hear = [&](double drift, const Sway* sway) {
        static_assert(windowPeriods == 2);
        Bins sound(periodFrames);
        const double step = recordingRate / double(rate) * (1 + drift * 1e-6);
        const auto sample = [&](int frame) {
            const double late = sway ? swayAt(*sway, double(frame) / rate) * rate : 0;
            return resampled(recording, from * recordingRate + (frame + late) * step);
        };
        for (int frame = 0; frame < periodFrames; ++frame)
            sound[frame] = { sample(frame), sample(frame + periodFrames) };
        fourier(sound, false);
        Heard heard { { Bins(bins), Bins(bins) }, {} };
        auto& [periods, noise] = heard;
        for (int bin = 0; bin < bins; ++bin) {
            const auto here = sound[kFirstBin + bin];
            const auto mirrored = std::conj(sound[periodFrames - kFirstBin - bin]);
            periods[0][bin] = (here + mirrored) * 0.5f;
            periods[1][bin] = (here - mirrored) * Bin(0, -0.5f);
        }

        // By the frequencies that are nobody's; what lies between is as noisy.
        for (int part = 0; part < windowPeriods; ++part) {
            std::vector<int> places;
            std::vector<double> sums { 0 };
            for (int bin = 0; bin < bins; ++bin) {
                if (owners_[bin] == speakers()) {
                    places.push_back(bin);
                    sums.push_back(sums.back() + std::norm(periods[part][bin]));
                }
            }
            const int free = int(places.size());
            const double least = std::max(1e-6 * sums.back() / free, 1e-20);
            noise[part].resize(bins);
            int nearest = 0;
            for (int bin = 0; bin < bins; ++bin) {
                while (nearest + 1 < free && places[nearest + 1] <= bin)
                    ++nearest;
                const int first = std::max(0, nearest - kNoiseBins / 2);
                const int last = std::min(free, nearest + kNoiseBins / 2 + 1);
                noise[part][bin] = float(std::max((sums[last] - sums[first]) / (last - first), least));
            }
        }
        return heard;
    };

    const auto measure = [&](const Heard& heard, int speaker) {
        Best measured;
        auto& found = measured.found;
        measured.correlations.fill(Bins(bins));
        for (int bin = 0; bin < bins; ++bin) {
            if (owners_[bin] != speaker)
                continue;
            const auto reference = references[speaker][bin];
            for (int part = 0; part < windowPeriods; ++part) {
                const auto value = heard.periods[part][bin];
                const float noise = heard.noise[part][bin];
                measured.correlations[part][bin] = value * std::conj(reference) / (std::norm(reference) * noise);
                found.power += std::norm(value);
                found.noisePower += noise;
            }
        }
        return measured;
    };
    const auto whole = [&](const Best& measured) {
        Bins sum = measured.correlations[0];
        for (int bin = 0; bin < bins; ++bin)
            sum[bin] += measured.correlations[1][bin];
        return sum;
    };
    const auto keepBetter = [&](int speaker, Best&& measured, const std::vector<float>& response) {
        // How much it stands out, whatever its scale: undoing one's sway
        // spreads the others, and with them the noise all is measured by.
        double squares = 0;
        for (const float value : response) {
            const double square = double(value) * value;
            squares += square;
            measured.score += square * square;
        }
        measured.score /= std::max(squares * squares, 1e-300);
        if (measured.score <= best[speaker].score)
            return false;
        const auto first = firstArrival(response);
        measured.found.lateSeconds = first.frame / rate;
        measured.found.peakDb = first.peakDb;
        best[speaker] = std::move(measured);
        return true;
    };

    for (const double drift : kDriftPpm) {
        if (std::abs(drift) > kUsualDriftPpm
            && std::ranges::all_of(best, [](const Best& speaker) { return speaker.found.peakDb >= kClearPeakDb; }))
            break;
        const auto heard = hear(drift, nullptr);
        for (int speaker = 0; speaker < speakers(); speaker += 2) {
            const int other = speaker + 1 < speakers() ? speaker + 1 : speaker;
            std::array measured { measure(heard, speaker), measure(heard, other) };
            const auto pair = responses(whole(measured[0]), whole(measured[1]));
            for (int index = speaker; index <= other; ++index) {
                measured[index - speaker].drift = drift;
                keepBetter(index, std::move(measured[index - speaker]), pair[index - speaker]);
            }
        }
    }

    Fourier stroke(kStrokeFrames);
    for (int speaker = 0; speaker < speakers(); ++speaker) {
        const double drift = best[speaker].drift;
        Sway sway {};
        for (int pass = 0; pass < kSwayPasses && best[speaker].score > 0; ++pass) {
            const auto heard = hear(drift, &sway);
            Bins recorded;
            for (int part = 0; part < windowPeriods; ++part) {
                Bins sound(kStrokeFrames);
                for (int bin = 0; bin < bins; ++bin)
                    sound[bin] = heard.periods[part][bin] / (heard.noise[0][bin] + heard.noise[1][bin]);
                stroke(sound, true);
                recorded.insert(recorded.end(), sound.begin(), sound.end());
            }
            Bins reference(kStrokeFrames);
            for (int bin = 0; bin < bins; ++bin) {
                if (owners_[bin] == speaker) {
                    const double turns = double(kFirstBin + bin) * best[speaker].found.lateSeconds / periodSeconds;
                    reference[bin] = references[speaker][bin]
                        * Bin(std::polar(1.0, -2 * std::numbers::pi * std::fmod(turns, 1.0)));
                }
            }
            stroke(reference, true);
            const auto more = follow(recorded, reference);
            for (int block = 0; block < kBlocks; ++block)
                sway[block] += more[block];
            auto measured = measure(hear(drift, &sway), speaker);
            measured.drift = drift;
            const auto response = responses(whole(measured), whole(measured))[0];
            if (!keepBetter(speaker, std::move(measured), response))
                break;
        }
    }

    std::vector<Found> result;
    for (auto& speaker : best) {
        auto found = speaker.found;
        if (speaker.score > 0) {
            const auto apart = responses(speaker.correlations[0], speaker.correlations[1]);
            const auto agrees = [&](const std::vector<float>& response) {
                const double difference = std::abs(firstArrival(response).frame / rate - found.lateSeconds);
                return std::min(difference, periodSeconds - difference) <= kSteadySeconds;
            };
            found.steady = found.peakDb >= surePeakDb && agrees(apart[0]) && agrees(apart[1]);
        }
        // From the spectrum's squares, both halves of it, to the sound's own.
        const double scale = 2.0 / windowPeriods / (double(periodFrames) * periodFrames);
        found.noisePower *= scale;
        found.power = std::max(0.0, found.power * scale - found.noisePower);
        result.push_back(found);
    }
    return result;
}

} // namespace WebRemote
