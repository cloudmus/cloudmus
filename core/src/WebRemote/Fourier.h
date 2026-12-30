#pragma once

#include <complex>
#include <vector>

namespace WebRemote {

using Bin = std::complex<float>;
using Bins = std::vector<Bin>;

// Of any length made of 2, 3 and 5, by Stockham's method.
class Fourier {
public:
    explicit Fourier(int size);
    // The nearest such length that isn't less.
    static int sizeFor(int least);
    // The inverse isn't scaled.
    void operator()(Bins& values, bool inverse);

private:
    Bins roots_;
    Bins scratch_;
    std::vector<size_t> factors_;
};

} // namespace WebRemote
