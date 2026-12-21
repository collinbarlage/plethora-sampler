#include "Fft.h"

#include <cassert>
#include <cmath>
#include <utility>

namespace plethora
{

size_t Fft::nextPowerOfTwo (size_t value)
{
    size_t p = 1;
    while (p < value)
        p <<= 1;
    return p;
}

Fft::Fft (size_t size) : n (size)
{
    assert (n >= 2 && (n & (n - 1)) == 0);

    constexpr double pi = 3.14159265358979323846;

    twiddles.resize (n / 2);
    for (size_t k = 0; k < n / 2; ++k)
    {
        const auto angle = -2.0 * pi * (double) k / (double) n;
        twiddles[k] = { (float) std::cos (angle), (float) std::sin (angle) };
    }

    size_t bits = 0;
    while (((size_t) 1 << bits) < n)
        ++bits;

    bitReversed.resize (n);
    for (size_t i = 0; i < n; ++i)
    {
        size_t r = 0;
        for (size_t b = 0; b < bits; ++b)
            if (i & ((size_t) 1 << b))
                r |= (size_t) 1 << (bits - 1 - b);
        bitReversed[i] = r;
    }
}

void Fft::transform (std::complex<float>* data, bool inverse) const
{
    for (size_t i = 0; i < n; ++i)
        if (i < bitReversed[i])
            std::swap (data[i], data[bitReversed[i]]);

    for (size_t length = 2; length <= n; length <<= 1)
    {
        const auto half = length / 2;
        const auto stride = n / length;

        for (size_t start = 0; start < n; start += length)
        {
            for (size_t k = 0; k < half; ++k)
            {
                auto w = twiddles[k * stride];
                if (inverse)
                    w = std::conj (w);

                const auto a = data[start + k];
                const auto b = data[start + k + half] * w;
                data[start + k] = a + b;
                data[start + k + half] = a - b;
            }
        }
    }

    if (inverse)
    {
        const auto scale = 1.0f / (float) n;
        for (size_t i = 0; i < n; ++i)
            data[i] *= scale;
    }
}

} // namespace plethora
