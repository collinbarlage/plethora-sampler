#include <plethora/Resampler.h>

#include <algorithm>
#include <cmath>

namespace plethora
{

namespace
{
    constexpr int zeroCrossings = 16;      // kernel half-width, in zero crossings
    constexpr int tableResolution = 512;   // table entries per zero crossing

    constexpr double pi = 3.14159265358979323846;

    // Blackman-windowed sinc, tabulated over [0, zeroCrossings].
    const std::vector<float>& kernelTable()
    {
        static const std::vector<float> table = []
        {
            std::vector<float> t ((size_t) (zeroCrossings * tableResolution + 2));

            for (size_t i = 0; i < t.size(); ++i)
            {
                const auto x = (double) i / tableResolution;
                const auto sinc = x == 0.0 ? 1.0 : std::sin (pi * x) / (pi * x);
                const auto w = x >= zeroCrossings ? 0.0
                             : 0.42 + 0.5 * std::cos (pi * x / zeroCrossings) + 0.08 * std::cos (2.0 * pi * x / zeroCrossings);
                t[i] = (float) (sinc * w);
            }

            return t;
        }();

        return table;
    }

    inline float kernel (double x)   // x >= 0, in zero crossings
    {
        const auto& t = kernelTable();
        const auto pos = x * tableResolution;
        const auto i = (size_t) pos;

        if (i + 1 >= t.size())
            return 0.0f;

        const auto frac = (float) (pos - (double) i);
        return t[i] + frac * (t[i + 1] - t[i]);
    }
}

std::vector<float> resample (const std::vector<float>& input, double step, size_t outputLength)
{
    std::vector<float> output (outputLength, 0.0f);

    if (input.empty() || step <= 0.0)
        return output;

    const auto cutoff = std::min (1.0, 1.0 / step);          // fraction of Nyquist kept
    const auto halfWidth = zeroCrossings / cutoff;            // in input samples
    const auto inputLength = (long long) input.size();

    for (size_t i = 0; i < outputLength; ++i)
    {
        const auto t = (double) i * step;
        const auto first = std::max (0LL, (long long) std::ceil (t - halfWidth));
        const auto last  = std::min (inputLength - 1, (long long) std::floor (t + halfWidth));

        double sum = 0.0;

        for (auto j = first; j <= last; ++j)
            sum += (double) input[(size_t) j] * kernel (std::abs (t - (double) j) * cutoff);

        output[i] = (float) (sum * cutoff);
    }

    return output;
}

} // namespace plethora
