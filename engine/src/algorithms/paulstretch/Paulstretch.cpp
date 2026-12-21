#include "Paulstretch.h"

#include "../../PitchByStretch.h"
#include "../../dsp/Fft.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>

namespace plethora
{

namespace
{
    const ParamSpec windowSpec { "window_ms", "Window", "ms", 20.0f, 2000.0f, 250.0f, 1.0f, true };

    constexpr double pi = 3.14159265358979323846;
    constexpr double twoPi = 2.0 * pi;

    /** xorshift64*: tiny, and the same sequence on every compiler (unlike std distributions). */
    class Random
    {
    public:
        explicit Random (uint64_t seed) : state (seed != 0 ? seed : 0x9E3779B97F4A7C15ull) {}

        /** Uniform in [0, 1). */
        double next() noexcept
        {
            state ^= state >> 12;
            state ^= state << 25;
            state ^= state >> 27;
            return (double) ((state * 0x2545F4914F6CDD1Dull) >> 11) * (1.0 / 9007199254740992.0);
        }

    private:
        uint64_t state;
    };
}

std::vector<ParamSpec> Paulstretch::parameters() const
{
    return { windowSpec };
}

AudioData Paulstretch::render (const AudioData& input, const RenderRequest& request, const ProgressCallback& progress) const
{
    const auto windowMs = (double) settingValue (request.settings, windowSpec);

    if (request.mode == Mode::timeStretch)
        return stretch (input, request.stretchFactor, windowMs, progress);

    return pitchShiftByStretching (input, request.semitones, progress,
                                   [&] (double ratio, const ProgressCallback& p) { return stretch (input, ratio, windowMs, p); });
}

AudioData Paulstretch::stretch (const AudioData& input, double factor, double windowMs, const ProgressCallback& progress)
{
    const auto numChannels = input.numChannels();
    const auto inputLength = input.numFrames();

    if (numChannels == 0 || inputLength == 0 || factor <= 0.0)
        return input;

    // Window length N (even), output hop N/2, input hop (N/2) / factor. FFT zero-padded to a power of two.
    const auto sr = input.sampleRate;
    const auto windowLength = (size_t) std::max (256.0, std::round (windowMs * sr / 1000.0 / 2.0) * 2.0);
    const auto half = windowLength / 2;
    const auto synthesisHop = half;
    const auto analysisHop = (double) synthesisHop / factor;

    const Fft fft (Fft::nextPowerOfTwo (windowLength));
    const auto fftSize = fft.size();
    const auto bins = fftSize / 2 + 1;

    const auto outputLength = (size_t) std::llround ((double) inputLength * factor);
    const auto numFrames = outputLength / synthesisHop + 2;

    std::vector<float> analysisWindow (windowLength), synthesisWindow (windowLength);
    double analysisPower = 0.0;

    for (size_t n = 0; n < windowLength; ++n)
    {
        analysisWindow[n]  = (float) (0.5 - 0.5 * std::cos (twoPi * (double) n / (double) windowLength));
        synthesisWindow[n] = (float) std::sin (pi * (double) n / (double) windowLength);
        analysisPower += (double) analysisWindow[n] * analysisWindow[n];
    }

    // A random-phase frame spreads the windowed segment's energy evenly over all fftSize
    // samples; this gain brings the per-sample power back to the input's.
    const auto gain = (float) std::sqrt ((double) fftSize / analysisPower);

    // Written straight into the result (no trimming copy): these can be very long.
    AudioData result;
    result.sampleRate = sr;
    result.channels.assign (numChannels, std::vector<float> (outputLength, 0.0f));

    std::vector<std::vector<std::complex<float>>> spectra (numChannels, std::vector<std::complex<float>> (fftSize));
    std::vector<std::complex<float>> rotation (bins);

    Random random (0x5EED0F5A11u);

    for (size_t t = 0; t < numFrames; ++t)
    {
        const auto inCentre = (long long) std::llround ((double) t * analysisHop);

        for (size_t ch = 0; ch < numChannels; ++ch)
        {
            auto& spectrum = spectra[ch];
            std::fill (spectrum.begin(), spectrum.end(), std::complex<float> {});
            const auto* src = input.channels[ch].data();

            for (size_t n = 0; n < windowLength; ++n)
            {
                const auto index = inCentre - (long long) half + (long long) n;
                if (index >= 0 && index < (long long) inputLength)
                    spectrum[(n + fftSize - half) % fftSize] = src[index] * analysisWindow[n];
            }

            fft.forward (spectrum.data());
        }

        // One random phase per bin, applied relative to the mid signal's phase.
        // DC and Nyquist stay real.
        rotation[0] = rotation[bins - 1] = 1.0f;

        for (size_t k = 1; k + 1 < bins; ++k)
        {
            std::complex<float> mid {};
            for (size_t ch = 0; ch < numChannels; ++ch)
                mid += spectra[ch][k];

            const auto target = twoPi * random.next();
            rotation[k] = std::polar (1.0f, (float) (target - (double) std::arg (mid)));
        }

        const auto outStart = (long long) (t * synthesisHop) - (long long) half;

        for (size_t ch = 0; ch < numChannels; ++ch)
        {
            auto& frame = spectra[ch];

            for (size_t k = 0; k < bins; ++k)
                frame[k] *= rotation[k];

            for (auto k = bins; k < fftSize; ++k)
                frame[k] = std::conj (frame[fftSize - k]);

            fft.inverse (frame.data());

            auto& dst = result.channels[ch];
            for (size_t n = 0; n < windowLength; ++n)
            {
                const auto i = outStart + (long long) n;
                if (i >= 0 && i < (long long) outputLength)
                    dst[(size_t) i] += frame[(n + fftSize - half) % fftSize].real() * synthesisWindow[n] * gain;
            }
        }

        if (progress && (t % 16) == 0)
            if (! progress ((double) t / (double) numFrames))
                return {};
    }

    if (progress)
        progress (1.0);

    return result;
}

} // namespace plethora
