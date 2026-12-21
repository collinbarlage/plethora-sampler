#pragma once

#include <complex>
#include <vector>

namespace plethora
{

/**
    In-place radix-2 complex FFT of a fixed power-of-two size.

    Kept deliberately small: the engine renders offline, so plain and correct
    beats fast. Twiddles and the bit-reversal table are computed once per size.
*/
class Fft
{
public:
    explicit Fft (size_t size);

    size_t size() const noexcept { return n; }

    /** Forward transform, no scaling. */
    void forward (std::complex<float>* data) const   { transform (data, false); }

    /** Inverse transform, scaled by 1/size so inverse(forward(x)) == x. */
    void inverse (std::complex<float>* data) const   { transform (data, true); }

    static size_t nextPowerOfTwo (size_t value);

private:
    void transform (std::complex<float>* data, bool inverse) const;

    size_t n;
    std::vector<std::complex<float>> twiddles;   // e^(-2πik/n), k < n/2
    std::vector<size_t> bitReversed;
};

} // namespace plethora
