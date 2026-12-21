#include "Wsola.h"

#include <plethora/Resampler.h>

#include <algorithm>
#include <cmath>

namespace plethora
{

namespace
{
    const ParamSpec windowSpec    { "window_ms",    "Grain",  "ms", 5.0f, 200.0f, 40.0f, 0.1f, true };
    const ParamSpec toleranceSpec { "tolerance_ms", "Search", "ms", 0.0f, 40.0f,  10.0f, 0.1f, false };

    constexpr double pi = 3.14159265358979323846;

    // Sum of a[i] * b[i] for i in [0, n)
    inline double dot (const float* a, const float* b, size_t n)
    {
        double sum = 0.0;
        for (size_t i = 0; i < n; ++i)
            sum += (double) a[i] * (double) b[i];
        return sum;
    }
}

std::vector<ParamSpec> Wsola::parameters() const
{
    return { windowSpec, toleranceSpec };
}

AudioData Wsola::render (const AudioData& input, const RenderRequest& request, const ProgressCallback& progress) const
{
    const auto windowMs    = (double) settingValue (request.settings, windowSpec);
    const auto toleranceMs = (double) settingValue (request.settings, toleranceSpec);

    if (request.mode == Mode::timeStretch)
        return stretch (input, request.stretchFactor, windowMs, toleranceMs, progress);

    // Pitch shift: stretch by the pitch ratio, then play it back that much faster.
    const auto ratio = std::pow (2.0, request.semitones / 12.0);

    if (std::abs (request.semitones) < 1.0e-9)
        return input;

    auto stretched = stretch (input, ratio, windowMs, toleranceMs, progress, 0.0, 0.85);

    if (stretched.channels.empty())
        return {};   // cancelled

    AudioData output;
    output.sampleRate = input.sampleRate;

    for (const auto& channel : stretched.channels)
        output.channels.push_back (resample (channel, ratio, input.numFrames()));

    if (progress)
        progress (1.0);

    return output;
}

AudioData Wsola::stretch (const AudioData& input, double factor, double windowMs, double toleranceMs,
                          const ProgressCallback& progress, double progressStart, double progressScale)
{
    const auto numChannels = input.numChannels();
    const auto inputLength = input.numFrames();

    if (numChannels == 0 || inputLength == 0 || factor <= 0.0)
        return input;

    const auto sr = input.sampleRate;

    // Grain length N (even), synthesis hop Hs = N/2 (50% Hann overlap sums to 1),
    // analysis hop Ha = Hs / factor, search tolerance in samples.
    const auto grain = (size_t) std::max (64.0, std::round (windowMs * sr / 1000.0 / 2.0) * 2.0);
    const auto synthesisHop = grain / 2;
    const auto analysisHop = (double) synthesisHop / factor;
    const auto tolerance = (size_t) std::round (toleranceMs * sr / 1000.0);

    const auto outputLength = (size_t) std::llround ((double) inputLength * factor);
    const auto numGrains = outputLength / synthesisHop + 2;

    // Pad the input so every read below stays in range.
    const auto padFront = grain + tolerance;
    const auto padBack  = grain + tolerance + (size_t) std::ceil (analysisHop) + synthesisHop + 8;
    const auto paddedLength = padFront + inputLength + padBack;

    std::vector<std::vector<float>> padded (numChannels, std::vector<float> (paddedLength, 0.0f));
    std::vector<float> mono (paddedLength, 0.0f);

    for (size_t ch = 0; ch < numChannels; ++ch)
    {
        std::copy (input.channels[ch].begin(), input.channels[ch].end(), padded[ch].begin() + (long long) padFront);

        for (size_t i = 0; i < inputLength; ++i)
            mono[padFront + i] += input.channels[ch][i] / (float) numChannels;
    }

    // Coarse similarity search runs on a decimated copy (much faster), then refines at full rate.
    const size_t decimation = grain >= 256 ? 4 : 1;
    std::vector<float> coarse (paddedLength / decimation, 0.0f);

    for (size_t i = 0; i < coarse.size(); ++i)
    {
        float sum = 0.0f;
        for (size_t j = 0; j < decimation; ++j)
            sum += mono[i * decimation + j];
        coarse[i] = sum / (float) decimation;
    }

    std::vector<float> window (grain);
    for (size_t n = 0; n < grain; ++n)
        window[n] = (float) (0.5 - 0.5 * std::cos (2.0 * pi * (double) n / (double) grain));

    const auto bufferLength = outputLength + grain + synthesisHop;
    std::vector<std::vector<float>> out (numChannels, std::vector<float> (bufferLength, 0.0f));
    std::vector<float> windowSum (bufferLength, 0.0f);

    const auto maxPosition = (long long) (paddedLength - grain - 1);
    long long previous = (long long) padFront;

    for (size_t k = 0; k < numGrains; ++k)
    {
        const auto nominal = (long long) padFront + (long long) std::llround ((double) k * analysisHop);
        auto position = std::min (nominal, maxPosition);

        if (k > 0 && tolerance > 0)
        {
            // The grain that would naturally follow the previous one; find the
            // candidate near `nominal` that looks most like it.
            const auto target = std::min (previous + (long long) synthesisHop, maxPosition);

            const auto coarseTol = (long long) (tolerance / decimation);
            const auto coarseLen = grain / decimation;
            const auto* targetCoarse = coarse.data() + target / (long long) decimation;

            long long bestOffset = 0;
            double bestScore = -1.0e300;

            for (long long d = -coarseTol; d <= coarseTol; ++d)
            {
                const auto start = nominal / (long long) decimation + d;
                if (start < 0 || start + (long long) coarseLen >= (long long) coarse.size())
                    continue;

                const auto score = dot (coarse.data() + start, targetCoarse, coarseLen);
                if (score > bestScore) { bestScore = score; bestOffset = d * (long long) decimation; }
            }

            // Refine around the coarse winner at full resolution.
            const auto tol = (long long) tolerance;
            const auto lo = std::max (-tol, bestOffset - (long long) decimation);
            const auto hi = std::min ( tol, bestOffset + (long long) decimation);
            bestScore = -1.0e300;
            long long refined = bestOffset;

            for (auto delta = lo; delta <= hi; ++delta)
            {
                const auto start = nominal + delta;
                if (start < 0 || start > maxPosition)
                    continue;

                const auto score = dot (mono.data() + start, mono.data() + target, grain);
                if (score > bestScore) { bestScore = score; refined = delta; }
            }

            position = std::clamp (nominal + refined, 0LL, maxPosition);
        }

        const auto outStart = k * synthesisHop;
        if (outStart + grain > bufferLength)
            break;

        for (size_t ch = 0; ch < numChannels; ++ch)
        {
            const auto* src = padded[ch].data() + position;
            auto* dst = out[ch].data() + outStart;

            for (size_t n = 0; n < grain; ++n)
                dst[n] += window[n] * src[n];
        }

        for (size_t n = 0; n < grain; ++n)
            windowSum[outStart + n] += window[n];

        previous = position;

        if (progress && (k % 64) == 0)
            if (! progress (progressStart + progressScale * (double) k / (double) numGrains))
                return {};
    }

    // Normalise by the summed window (exact reconstruction where only one grain contributes),
    // and trim to the target length.
    AudioData result;
    result.sampleRate = sr;

    for (size_t ch = 0; ch < numChannels; ++ch)
    {
        std::vector<float> channel (outputLength);

        for (size_t i = 0; i < outputLength; ++i)
            channel[i] = windowSum[i] > 1.0e-6f ? out[ch][i] / windowSum[i] : 0.0f;

        result.channels.push_back (std::move (channel));
    }

    if (progress)
        progress (progressStart + progressScale);

    return result;
}

} // namespace plethora
