#include "HiddenCodeSearch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

#include "Fourier.h"
#include "HiddenCode.h"
#include "MusicFrames.h"

namespace WebRemote {

namespace {

constexpr int kRate = HiddenCodeSearch::rate;
constexpr int kCancelSize = 2048;
constexpr int kCancelHop = 512;
constexpr int kLookSize = 1024;
constexpr int kLookHop = 512;
constexpr int kBlockFrames = 2 * kRate;
constexpr int kBlockStep = kRate;
constexpr double kDriftStepPpm = 10;
// What the music has told of the drift is about right.
constexpr double kDriftLeftPpm = 40;
constexpr double kDriftEchoSeconds = 0.06;
constexpr int kDriftStretches = 4;
constexpr int kDriftBins = 12;
constexpr double kDriftHighestHz = 4500;
constexpr int kDriftRounds = 2;
constexpr double kCoarsePpm = 40;
constexpr double kFinePpm = 10;
constexpr int kSwayFrames = 4;
// So short that a clock 300 ppm off hardly blurs the music within.
constexpr int kFarBlockFrames = kRate;
constexpr double kFirstArrivalSeconds = 0.03;
constexpr double kNearStrongest = 0.4;
constexpr double kOutOfChance = 6;
constexpr double kSameWaySeconds = 0.003;

int binAt(double hz, int size)
{
    return int(std::lround(hz * size / kRate));
}

double meanSquare(std::span<const float> sound)
{
    double sum = 0;
    for (const float value : sound)
        sum += double(value) * value;
    return sound.empty() ? 0 : sum / double(sound.size());
}

bool stopped(const HiddenCodeSearch::Options& options)
{
    return options.stop && options.stop->load(std::memory_order_relaxed);
}

double median(std::vector<float> values)
{
    const auto middle = values.begin() + std::ptrdiff_t(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

// Solves a x = b in place for a hermitian positive `a`, of which the lower
// half is given.
void solve(std::vector<std::complex<double>>& a, std::vector<std::complex<double>>& b)
{
    const size_t size = b.size();
    for (size_t row = 0; row < size; ++row) {
        for (size_t column = 0; column <= row; ++column) {
            auto sum = a[row * size + column];
            for (size_t k = 0; k < column; ++k)
                sum -= a[row * size + k] * std::conj(a[column * size + k]);
            a[row * size + column] = row == column ? std::sqrt(std::max(sum.real(), 1e-30)) : sum / a[column * size + column].real();
        }
    }
    for (size_t row = 0; row < size; ++row) {
        for (size_t k = 0; k < row; ++k)
            b[row] -= a[row * size + k] * b[k];
        b[row] /= a[row * size + row].real();
    }
    for (size_t row = size; row-- > 0;) {
        for (size_t k = row + 1; k < size; ++k)
            b[row] -= std::conj(a[k * size + row]) * b[k];
        b[row] /= a[row * size + row].real();
    }
}

// By frequency first: that's how it's gone through.
Bins turned(const Bins& from, int bins)
{
    const size_t total = from.size() / size_t(bins);
    Bins result(from.size());
    for (size_t frame = 0; frame < total; ++frame) {
        for (int bin = 0; bin < bins; ++bin)
            result[size_t(bin) * total + frame] = from[frame * bins + bin];
    }
    return result;
}

// One frequency of a recording as the music heard by several ways, from
// several speakers.
class Fit {
public:
    Fit(size_t sources, int total, double early, double echoSeconds)
        : sources_(sources)
        , before_(int(std::ceil(early * kRate / kCancelHop)))
        , ways_(before_ + int(std::ceil(echoSeconds * kRate / kCancelHop)))
        , total_(total)
        , matrix_(unknowns() * unknowns())
        , weights_(unknowns())
    {
    }

    size_t unknowns() const { return sources_ * size_t(ways_); }

    // The stretch of the recording. False if there's nothing to fit.
    bool listen(const Bin* heard, int from, int to)
    {
        heard_ = heard;
        from_ = from;
        length_ = to - from;
        real_.resize(unknowns() * size_t(length_));
        imaginary_.resize(real_.size());
        scale_.resize(size_t(length_));
        double power = 0;
        for (int frame = from; frame < to; ++frame)
            power += std::norm(heard[frame]);
        power /= length_;
        if (power <= 0)
            return false;
        // The quiet moments count as much as the loud ones: that's where the
        // noise is least.
        weighed_ = 0;
        for (int frame = 0; frame < length_; ++frame) {
            const double here = std::norm(heard[from + frame]);
            scale_[frame] = float(1 / std::sqrt(here + 0.05 * power));
            weighed_ += here * scale_[frame] * scale_[frame];
        }
        return true;
    }

    // What a speaker played then, all of the recording. `turn`: by so many
    // radians more at every frame, counted from the stretch's middle.
    void play(size_t source, const Bin* played, double turn = 0)
    {
        for (int way = 0; way < ways_; ++way) {
            const size_t row = (source * ways_ + way) * size_t(length_);
            for (int frame = 0; frame < length_; ++frame) {
                const int at = from_ + frame - way + before_;
                const Bin value = at >= 0 && at < total_ ? played[at] * scale_[frame] : Bin();
                real_[row + frame] = value.real();
                imaginary_[row + frame] = value.imag();
            }
            if (turn == 0)
                continue;
            auto phase = std::polar(1.0, -turn * length_ / 2);
            const auto step = std::polar(1.0, turn);
            for (int frame = 0; frame < length_; ++frame, phase *= step) {
                const Bin value = Bin(real_[row + frame], imaginary_[row + frame]) * Bin(phase);
                real_[row + frame] = value.real();
                imaginary_[row + frame] = value.imag();
            }
        }
        for (size_t row = source * ways_; row < (source + 1) * ways_; ++row) {
            const float* a = real_.data() + row * length_;
            const float* b = imaginary_.data() + row * length_;
            std::complex<double> sum;
            for (int frame = 0; frame < length_; ++frame) {
                const auto value = heard_[from_ + frame] * scale_[frame];
                sum += std::complex<double>(a[frame] * value.real() + b[frame] * value.imag(),
                    a[frame] * value.imag() - b[frame] * value.real());
            }
            weights_[row] = sum;
        }
    }

    // To be called once all have played, and for one that has played anew.
    void relate(size_t source)
    {
        const size_t first = source * ways_;
        const size_t end = first + ways_;
        for (size_t row = first; row < end; ++row) {
            for (size_t column = 0; column <= row; ++column)
                matrix_[row * unknowns() + column] = product(row, column);
        }
        for (size_t row = end; row < unknowns(); ++row) {
            for (size_t column = first; column < end; ++column)
                matrix_[row * unknowns() + column] = product(row, column);
        }
    }
    void relateAll()
    {
        for (size_t row = 0; row < unknowns(); ++row) {
            for (size_t column = 0; column <= row; ++column)
                matrix_[row * unknowns() + column] = product(row, column);
        }
    }

    // How much of the recording is left without the music, 0 to 1. `rest`,
    // if any, is the recording from its beginning, to take the music out of.
    double solved(Bin* rest = nullptr) const
    {
        double trace = 0;
        for (size_t row = 0; row < unknowns(); ++row)
            trace += matrix_[row * unknowns() + row].real();
        if (trace <= 0)
            return 1;
        auto matrix = matrix_;
        auto weights = weights_;
        for (size_t row = 0; row < unknowns(); ++row)
            matrix[row * unknowns() + row] += 1e-3 * trace / double(unknowns());
        solve(matrix, weights);
        double explained = 0;
        for (size_t row = 0; row < unknowns(); ++row)
            explained += (std::conj(weights[row]) * weights_[row]).real();
        for (size_t row = 0; rest && row < unknowns(); ++row) {
            const float* a = real_.data() + row * length_;
            const float* b = imaginary_.data() + row * length_;
            const Bin weight(weights[row]);
            for (int frame = 0; frame < length_; ++frame) {
                rest[from_ + frame] -= Bin(a[frame] * weight.real() - b[frame] * weight.imag(),
                                           a[frame] * weight.imag() + b[frame] * weight.real())
                    / scale_[frame];
            }
        }
        return std::clamp(1 - explained / weighed_, 1e-6, 1.0);
    }

private:
    std::complex<double> product(size_t row, size_t column) const
    {
        const float* a = real_.data() + row * length_;
        const float* b = imaginary_.data() + row * length_;
        const float* c = real_.data() + column * length_;
        const float* d = imaginary_.data() + column * length_;
        // In fours, for the compiler to take them together.
        std::array<float, 4> x {};
        std::array<float, 4> y {};
        int frame = 0;
        for (; frame + 4 <= length_; frame += 4) {
            for (int k = 0; k < 4; ++k) {
                x[k] += a[frame + k] * c[frame + k] + b[frame + k] * d[frame + k];
                y[k] += a[frame + k] * d[frame + k] - b[frame + k] * c[frame + k];
            }
        }
        double sumX = double(x[0]) + x[1] + x[2] + x[3];
        double sumY = double(y[0]) + y[1] + y[2] + y[3];
        for (; frame < length_; ++frame) {
            sumX += a[frame] * c[frame] + b[frame] * d[frame];
            sumY += a[frame] * d[frame] - b[frame] * c[frame];
        }
        return { sumX, sumY };
    }

    size_t sources_;
    int before_;
    int ways_;
    int total_;
    const Bin* heard_ = nullptr;
    int from_ = 0;
    int length_ = 0;
    double weighed_ = 0;
    std::vector<float> scale_;
    std::vector<float> real_;
    std::vector<float> imaginary_;
    std::vector<std::complex<double>> matrix_; // the lower half
    std::vector<std::complex<double>> weights_;
};

MusicFrames cancelFrames()
{
    return { kCancelSize, kCancelHop, binAt(HiddenCode::lowestHz * 0.9, kCancelSize),
        binAt(HiddenCode::highestHz * 1.02, kCancelSize) };
}

int stretchFor(size_t unknowns, double seconds)
{
    return std::max(int(unknowns) * 4, int(seconds * kRate / kCancelHop));
}

// What of the recording doesn't follow from the music, by itself or by the
// echoes of it: fitted anew every few seconds, for each frequency alone.
std::vector<float> withoutMusic(std::span<const float> recording, const std::vector<HiddenCodeSearch::Speaker>& speakers,
    const HiddenCodeSearch::Options& options)
{
    auto frames = cancelFrames();
    const int bins = frames.bins();
    const auto wanted = turned(frames.split(recording), bins);
    const int total = int(wanted.size() / bins);
    std::vector<Bins> music;
    for (const auto& speaker : speakers)
        music.push_back(turned(frames.split(speaker.music), bins));
    Fit fit(music.size(), total, options.early, options.echoSeconds);
    const int stretch = stretchFor(fit.unknowns(), options.steadySeconds);

    Bins left = wanted;
    for (int bin = 0; bin < bins && !stopped(options); ++bin) {
        const size_t row = size_t(bin) * total;
        for (int from = 0; from < total;) {
            const int to = total - from < 2 * stretch ? total : from + stretch;
            if (fit.listen(wanted.data() + row, from, to)) {
                for (size_t source = 0; source < music.size(); ++source)
                    fit.play(source, music[source].data() + row);
                fit.relateAll();
                fit.solved(left.data() + row);
            }
            from = to;
        }
    }
    Bins back(left.size());
    for (int bin = 0; bin < bins; ++bin) {
        for (int frame = 0; frame < total; ++frame)
            back[size_t(frame) * bins + bin] = left[size_t(bin) * total + frame];
    }
    return frames.join(back, recording.size());
}

struct Whitened {
    std::vector<float> sound;
    std::vector<float> power; // of its frames
    int bins;
};

// Every moment and frequency counts by how little else there is.
Whitened whitened(MusicFrames& frames, std::span<const float> sound)
{
    const EarBands bands(frames);
    auto heard = frames.split(sound);
    const int bins = frames.bins();
    const int total = int(heard.size() / bins);
    std::vector<float> power(heard.size());
    for (int frame = 0; frame < total; ++frame)
        bands.smooth(heard.data() + size_t(frame) * bins, power.data() + size_t(frame) * bins);
    std::vector<float> least(bins);
    std::vector<float> column(total);
    for (int bin = 0; bin < bins; ++bin) {
        for (int frame = 0; frame < total; ++frame)
            column[frame] = power[size_t(frame) * bins + bin];
        std::nth_element(column.begin(), column.begin() + total / 10, column.end());
        least[bin] = std::max(column[total / 10], 1e-20f);
    }
    Whitened result { {}, std::vector<float>(heard.size()), bins };
    for (int frame = 0; frame < total; ++frame) {
        const int before = std::max(0, frame - 1);
        const int after = std::min(total - 1, frame + 1);
        for (int bin = 0; bin < bins; ++bin) {
            const size_t at = size_t(frame) * bins + bin;
            const float around = (power[size_t(before) * bins + bin] + power[at] + power[size_t(after) * bins + bin]) / 3;
            heard[at] /= around + least[bin];
            result.power[at] = std::norm(heard[at]);
        }
    }
    result.sound = frames.join(heard, sound.size());
    return result;
}

} // namespace

double HiddenCodeSearch::arrival(std::span<const float> recording, std::span<const float> music, double reachSeconds)
{
    const int reach = int(reachSeconds * kRate);
    const int block = 4 * kRate;
    const int size = Fourier::sizeFor(block + 2 * reach);
    Fourier fourier(size);
    std::vector<double> sum(size_t(2 * reach));
    const int low = binAt(HiddenCode::lowestHz, size);
    const int high = binAt(HiddenCode::highestHz, size);
    const auto length = std::ptrdiff_t(std::min(recording.size(), music.size()));
    for (std::ptrdiff_t start = reach; start + block + reach <= length; start += block / 2) {
        Bins heard(size);
        Bins played(size);
        for (int frame = 0; frame < block + 2 * reach; ++frame)
            heard[frame] = recording[start - reach + frame];
        for (int frame = 0; frame < block; ++frame)
            played[frame] = music[start + frame] * float(std::sin(std::numbers::pi * (frame + 0.5) / block));
        fourier(heard, false);
        fourier(played, false);
        for (int bin = 0; bin < size; ++bin) {
            const Bin product = bin >= low && bin < high ? heard[bin] * std::conj(played[bin]) : Bin();
            const float loud = std::abs(product);
            heard[bin] = loud > 0 ? product / loud : Bin();
        }
        fourier(heard, true);
        for (int lag = 0; lag < 2 * reach; ++lag)
            sum[lag] += std::norm(heard[lag]);
    }
    return double(std::max_element(sum.begin(), sum.end()) - sum.begin() - reach) / kRate;
}

HiddenCodeSearch::Found HiddenCodeSearch::farOff(std::span<const float> rest, std::span<const float> music,
    double beyondSeconds, double reachSeconds, const Options& options)
{
    Found found;
    const int reach = int(reachSeconds * kRate);
    const int beyond = int(beyondSeconds * kRate);
    if (reach <= beyond)
        return found;
    const int lags = 2 * reach;
    const int size = Fourier::sizeFor(kFarBlockFrames + lags);
    Fourier fourier(size);
    const int low = binAt(HiddenCode::lowestHz, size);
    const int high = binAt(HiddenCode::highestHz, size);
    const int length = int(std::min(rest.size(), music.size()));
    std::vector<int> starts;
    std::vector<std::vector<float>> responses;
    for (int start = reach; start + kFarBlockFrames + reach <= length && !stopped(options); start += kFarBlockFrames / 2) {
        Bins heard(size);
        Bins played(size);
        for (int frame = 0; frame < kFarBlockFrames + lags; ++frame)
            heard[frame] = rest[start - reach + frame];
        for (int frame = 0; frame < kFarBlockFrames; ++frame)
            played[frame] = music[start + frame] * float(std::sin(std::numbers::pi * (frame + 0.5) / kFarBlockFrames));
        fourier(heard, false);
        fourier(played, false);
        for (int bin = 0; bin < size; ++bin) {
            const Bin product = bin >= low && bin < high ? heard[bin] * std::conj(played[bin]) : Bin();
            const float loud = std::abs(product);
            heard[bin] = loud > 0 ? product / loud : Bin();
        }
        fourier(heard, true);
        std::vector<float> response(lags);
        for (int lag = 0; lag < lags; ++lag)
            response[lag] = std::norm(heard[lag]);
        responses.push_back(std::move(response));
        starts.push_back(start);
    }
    if (starts.empty())
        return found;

    const int drifts = int(options.clockPpm / kCoarsePpm);
    for (int drift = -drifts; drift <= drifts && !stopped(options); ++drift) {
        std::vector<float> sum(lags);
        for (size_t block = 0; block < starts.size(); ++block) {
            const double seconds = (starts[block] + kFarBlockFrames / 2.0 - double(length) / 2) / kRate;
            const int shift = int(std::lround(seconds * drift * kCoarsePpm * 1e-6 * kRate));
            const auto& response = responses[block];
            for (int lag = 0; lag < lags; ++lag) {
                float most = 0;
                // Over 15 s half a step of the drift is so much.
                for (int sway = -4 * kSwayFrames; sway <= 4 * kSwayFrames; sway += 2) {
                    const int at = lag + shift + sway;
                    if (at >= 0 && at < lags)
                        most = std::max(most, response[at]);
                }
                sum[lag] += most;
            }
        }
        const double usual = median(sum);
        std::vector<float> apart(sum);
        for (auto& value : apart)
            value = std::abs(value - float(usual));
        const double spread = std::max(1.4826 * median(std::move(apart)), 1e-30);
        for (int lag = 0; lag < lags; ++lag) {
            const double certainty = (sum[lag] - usual) / spread;
            if (std::abs(lag - reach) > beyond && certainty > found.certainty)
                found = { double(lag - reach) / kRate, certainty, drift * kCoarsePpm, certainty >= options.sure };
        }
    }
    return found;
}

std::vector<double> HiddenCodeSearch::drifts(
    std::span<const float> recording, const std::vector<std::vector<float>>& music, const Options& options)
{
    std::vector<double> found(music.size());
    auto frames = cancelFrames();
    const int bins = frames.bins();
    const auto heard = turned(frames.split(recording), bins);
    const int total = int(heard.size() / bins);
    // Fewer echoes will do for that.
    Fit shape(music.size(), total, options.early, std::min(options.echoSeconds, kDriftEchoSeconds));
    const int stretch = stretchFor(shape.unknowns(), options.steadySeconds);
    if (options.clockPpm <= 0 || music.empty() || total < stretch)
        return found;
    std::vector<Bins> played;
    for (const auto& sound : music)
        played.push_back(turned(frames.split(sound), bins));

    struct Spot {
        Fit fit;
        int bin;
    };
    std::vector<Spot> spots;
    const int stretches = std::min(kDriftStretches, total / stretch);
    const int first = binAt(HiddenCode::lowestHz * 0.9, kCancelSize);
    const int lowest = binAt(HiddenCode::lowestHz, kCancelSize);
    const int highest = binAt(kDriftHighestHz, kCancelSize);
    for (int part = 0; part < stretches; ++part) {
        const int from = stretches > 1 ? int(std::int64_t(total - stretch) * part / (stretches - 1)) : (total - stretch) / 2;
        for (int each = 0; each < kDriftBins; ++each) {
            // Not the same ones every time.
            const int bin = lowest + ((each * stretches + part) * (highest - lowest)) / (kDriftBins * stretches) - first;
            Spot spot { shape, bin };
            if (!spot.fit.listen(heard.data() + size_t(bin) * total, from, from + stretch))
                continue;
            for (size_t source = 0; source < music.size(); ++source)
                spot.fit.play(source, played[source].data() + size_t(bin) * total);
            spot.fit.relateAll();
            spots.push_back(std::move(spot));
        }
    }
    // A stretch so short that the ways of the sound still fit in turns by the
    // drift alone, so every frequency tells it by itself.
    const auto left = [&](size_t source, double ppm) {
        double sum = 0;
        for (auto& spot : spots) {
            const double hz = double(spot.bin + first) * kRate / kCancelSize;
            spot.fit.play(source, played[source].data() + size_t(spot.bin) * total,
                -2 * std::numbers::pi * hz * ppm * 1e-6 * kCancelHop / kRate);
            spot.fit.relate(source);
            sum += std::log(spot.fit.solved());
        }
        return sum;
    };
    for (int round = 0; round < kDriftRounds; ++round) {
        // The player last: its clock is the steadiest.
        for (size_t turn = 1; turn <= music.size(); ++turn) {
            const size_t source = turn % music.size();
            double best = found[source];
            double least = left(source, best);
            const auto attempt = [&](double ppm) {
                if (std::abs(ppm) > options.clockPpm || stopped(options))
                    return;
                if (const double now = left(source, ppm); now < least) {
                    least = now;
                    best = ppm;
                }
            };
            if (round == 0) {
                for (double ppm = -std::floor(options.clockPpm / kCoarsePpm) * kCoarsePpm; ppm <= options.clockPpm; ppm += kCoarsePpm)
                    attempt(ppm);
            }
            for (double step = round == 0 ? kCoarsePpm / 2 : kFinePpm * 2; step >= kFinePpm; step /= 2) {
                const double around = best;
                attempt(around - step);
                attempt(around + step);
            }
            found[source] = best;
            left(source, best);
        }
    }
    return found;
}

HiddenCodeSearch::Result HiddenCodeSearch::look(
    std::span<const float> recording, const std::vector<Speaker>& speakers, const Options& options)
{
    Result result;
    result.speakers.resize(speakers.size());
    const int reach = int(options.reachSeconds * kRate);
    const int lags = 2 * reach;
    const int guard = (reach + kLookHop - 1) / kLookHop + 1;
    std::vector<int> starts;
    for (int start = reach + kRate / 2; start + kBlockFrames + reach + guard * kLookHop < int(recording.size()); start += kBlockStep)
        starts.push_back(start);
    if (starts.size() < 3)
        return result;

    MusicFrames frames(kLookSize, kLookHop, binAt(HiddenCode::lowestHz, kLookSize) + 1, binAt(HiddenCode::highestHz, kLookSize));
    std::vector<float> rest(recording.begin(), recording.end());
    if (options.takeMusicOut) {
        rest = withoutMusic(recording, speakers, options);
        const auto band = frames.join(frames.split(recording), recording.size());
        const auto quiet = frames.join(frames.split(rest), rest.size());
        result.musicOutDb = 10 * std::log10(std::max(meanSquare(band), 1e-20) / std::max(meanSquare(quiet), 1e-20));
    }
    const auto listened = whitened(frames, rest);
    const int bins = listened.bins;

    const int size = Fourier::sizeFor(kBlockFrames + lags);
    Fourier fourier(size);
    std::vector<Bins> heard(starts.size());
    std::vector<float> fade(kBlockFrames);
    for (int frame = 0; frame < kBlockFrames; ++frame)
        fade[frame] = float(std::sin(std::numbers::pi * (frame + 0.5) / kBlockFrames));
    for (size_t block = 0; block < starts.size(); ++block) {
        heard[block].resize(size);
        for (int frame = 0; frame < kBlockFrames + lags; ++frame)
            heard[block][frame] = listened.sound[starts[block] - reach + frame];
        fourier(heard[block], false);
    }

    const int drifts = int(std::min(options.clockPpm, kDriftLeftPpm) / kDriftStepPpm);
    for (size_t index = 0; index < speakers.size() && !stopped(options); ++index) {
        const auto& speaker = speakers[index];
        const auto played = frames.split(speaker.code);
        std::vector<std::vector<float>> responses;
        for (size_t block = 0; block < starts.size(); ++block) {
            const int start = starts[block];
            Bins sound(size);
            for (int frame = 0; frame < kBlockFrames; ++frame)
                sound[frame] = speaker.code[start + frame] * fade[frame];
            fourier(sound, false);
            for (int bin = 0; bin < size; ++bin)
                sound[bin] = bin < size / 2 ? heard[block][bin] * std::conj(sound[bin]) : Bin();
            fourier(sound, true);
            // Against what chance alone gives at this lag: both the code and
            // the rest come and go with the music.
            std::vector<double> chance(2 * guard + 1);
            for (int shift = -guard; shift <= guard; ++shift) {
                double sum = 0;
                for (int frame = start / kLookHop; frame < (start + kBlockFrames) / kLookHop; ++frame) {
                    const auto* a = played.data() + size_t(frame) * bins;
                    const auto* b = listened.power.data() + size_t(frame + shift) * bins;
                    float part = 0;
                    for (int bin = 0; bin < bins; ++bin)
                        part += std::norm(a[bin]) * b[bin];
                    sum += part;
                }
                chance[shift + guard] = sum;
            }
            std::vector<float> response(lags);
            for (int lag = 0; lag < lags; ++lag) {
                const double place = double(lag - reach) / kLookHop + guard;
                const int whole = int(place);
                const double usual = chance[whole] + (chance[whole + 1] - chance[whole]) * (place - whole);
                response[lag] = usual > 0 ? float(std::norm(sound[lag]) / usual) : 0;
            }
            responses.push_back(std::move(response));
        }

        auto& found = result.speakers[index];
        std::vector<float> best;
        for (int drift = -drifts; drift <= drifts; ++drift) {
            std::vector<float> sum(lags);
            for (size_t block = 0; block < starts.size(); ++block) {
                const double seconds = (starts[block] + kBlockFrames / 2.0 - double(recording.size()) / 2) / kRate;
                const int shift = int(std::lround(seconds * drift * kDriftStepPpm * 1e-6 * kRate));
                const auto& response = responses[block];
                for (int lag = 0; lag < lags; ++lag) {
                    float most = 0;
                    for (int sway = -kSwayFrames; sway <= kSwayFrames; sway += 2) {
                        const int at = lag + shift + sway;
                        if (at >= 0 && at < lags)
                            most = std::max(most, response[at]);
                    }
                    sum[lag] += most;
                }
            }
            const double usual = median(sum);
            std::vector<float> apart(sum);
            for (auto& value : apart)
                value = std::abs(value - float(usual));
            const double spread = std::max(1.4826 * median(std::move(apart)), 1e-30);
            for (auto& value : sum)
                value = float((value - usual) / spread);
            const double top = *std::max_element(sum.begin(), sum.end());
            if (best.empty() || top > found.certainty) {
                found.certainty = top;
                found.driftPpm = drift * kDriftStepPpm;
                best = std::move(sum);
            }
        }

        // The echo may be the louder; the first that stands out is the
        // direct sound, or else the one that was taken for it before.
        const int top = int(std::max_element(best.begin(), best.end()) - best.begin());
        const double enough = std::max(kOutOfChance, kNearStrongest * found.certainty);
        const auto highest = [&](int from, int to) {
            return int(std::max_element(best.begin() + std::max(0, from), best.begin() + std::min(lags, to)) - best.begin());
        };
        int peak = top;
        for (int lag = std::max(0, top - int(kFirstArrivalSeconds * kRate)); lag < top; ++lag) {
            if (best[lag] >= enough) {
                peak = highest(lag, lag + kRate / 1600);
                break;
            }
        }
        if (index && speaker.before && result.speakers.front().certainty >= options.sure) {
            const int expected = reach + int(std::lround((result.speakers.front().lateSeconds + *speaker.before) * kRate));
            const int near = int(kSameWaySeconds * kRate);
            if (expected - near >= 0 && expected + near < lags) {
                const int same = highest(expected - near, expected + near + 1);
                if (best[same] >= enough)
                    peak = same;
            }
        }
        found.lateSeconds = double(peak - reach) / kRate;
        found.sure = found.certainty >= options.sure;
    }
    result.rest = std::move(rest);
    return result;
}

} // namespace WebRemote
