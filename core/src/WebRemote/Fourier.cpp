#include "Fourier.h"

#include <algorithm>
#include <array>
#include <numbers>

namespace WebRemote {

namespace {

void conjugate(Bins& values)
{
    for (auto& value : values)
        value = std::conj(value);
}

} // namespace

Fourier::Fourier(int size)
    : roots_(size)
    , scratch_(size)
{
    for (int index = 0; index < size; ++index)
        roots_[index] = Bin(std::polar(1.0, -2 * std::numbers::pi * index / size));
    for (int left = size; left > 1; left /= int(factors_.back()))
        factors_.push_back(left % 4 == 0 ? 4 : left % 5 == 0 ? 5 : left % 3 == 0 ? 3 : 2);
}

int Fourier::sizeFor(int least)
{
    for (int size = least;; ++size) {
        int left = size;
        for (const int factor : { 2, 3, 5 }) {
            while (left % factor == 0)
                left /= factor;
        }
        if (left == 1)
            return size;
    }
}

void Fourier::operator()(Bins& values, bool inverse)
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

} // namespace WebRemote
