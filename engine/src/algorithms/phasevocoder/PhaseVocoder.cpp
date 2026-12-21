#include "PhaseVocoder.h"

#include "../../dsp/Fft.h"

#include <plethora/Resampler.h>

#include <algorithm>
#include <cmath>
#include <complex>

namespace plethora
{

namespace
{
    const ParamSpec windowSpec { "window_ms",  "Window", "ms", 10.0f, 250.0f, 80.0f,  0.1f, true };
    const ParamSpec lockSpec   { "phase_lock", "Lock",   "%",  0.0f,  100.0f, 100.0f, 1.0f, false };

    constexpr double pi = 3.14159265358979323846;
    constexpr double twoPi = 2.0 * pi;

    inline double wrapPhase (double x)
    {
        return x - twoPi * std::round (x / twoPi);
    }

    /** For every bin, the spectral peak whose region it belongs to (Laroche & Dolson):
        a peak is louder than its two neighbours on each side, and regions split at the
        quietest bin between neighbouring peaks. Returns false when there are no peaks. */
    bool findPeakOwners (const std::vector<double>& magnitude, std::vector<size_t>& owner, std::vector<size_t>& peaks)
    {
        const auto bins = magnitude.size();
        peaks.clear();

        for (size_t k = 2; k + 2 < bins; ++k)
        {
            const auto m = magnitude[k];
            if (m > magnitude[k - 1] && m > magnitude[k + 1] && m >= magnitude[k - 2] && m >= magnitude[k + 2] && m > 0.0)
                peaks.push_back (k);
        }

        if (peaks.empty())
            return false;

        size_t start = 0;
        for (size_t i = 0; i < peaks.size(); ++i)
        {
            auto end = bins - 1;

            if (i + 1 < peaks.size())
            {
                end = peaks[i];
                for (auto k = peaks[i] + 1; k < peaks[i + 1]; ++k)
                    if (magnitude[k] < magnitude[end])
                        end = k;
            }

            for (auto k = start; k <= end; ++k)
                owner[k] = peaks[i];

            start = end + 1;
        }

        return true;
    }
}

std::vector<ParamSpec> PhaseVocoder::parameters() const
{
    return { windowSpec, lockSpec };
}

AudioData PhaseVocoder::render (const AudioData& input, const RenderRequest& request, const ProgressCallback& progress) const
{
    const auto windowMs = (double) settingValue (request.settings, windowSpec);
    const auto lock     = (double) settingValue (request.settings, lockSpec) / 100.0;

    if (request.mode == Mode::timeStretch)
        return stretch (input, request.stretchFactor, windowMs, lock, progress);

    // Pitch shift: stretch by the pitch ratio, then play it back that much faster.
    if (std::abs (request.semitones) < 1.0e-9)
        return input;

    const auto ratio = std::pow (2.0, request.semitones / 12.0);
    auto stretched = stretch (input, ratio, windowMs, lock, progress, 0.0, 0.85);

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

AudioData PhaseVocoder::stretch (const AudioData& input, double factor, double windowMs, double lock,
                                 const ProgressCallback& progress, double progressStart, double progressScale)
{
    const auto numChannels = input.numChannels();
    const auto inputLength = input.numFrames();

    if (numChannels == 0 || inputLength == 0 || factor <= 0.0)
        return input;

    lock = std::clamp (lock, 0.0, 1.0);

    // Window length N (a multiple of 4), 75 % overlap at the output: synthesis hop Hs = N/4.
    // The FFT is the next power of two (zero-padded), analysis hop Ha = Hs / factor.
    const auto sr = input.sampleRate;
    const auto windowLength = (size_t) std::max (256.0, std::round (windowMs * sr / 1000.0 / 4.0) * 4.0);
    const auto half = windowLength / 2;
    const auto synthesisHop = windowLength / 4;
    const auto analysisHop = (double) synthesisHop / factor;

    const Fft fft (Fft::nextPowerOfTwo (windowLength));
    const auto fftSize = fft.size();
    const auto bins = fftSize / 2 + 1;

    const auto outputLength = (size_t) std::llround ((double) inputLength * factor);
    const auto numFrames = outputLength / synthesisHop + 2;

    // Periodic Hann for analysis and synthesis; Hann² at 75 % overlap sums to a constant 1.5.
    std::vector<float> window (windowLength);
    for (size_t n = 0; n < windowLength; ++n)
        window[n] = (float) (0.5 - 0.5 * std::cos (twoPi * (double) n / (double) windowLength));

    // Frame t is centred on output sample t*Hs; buffers are offset by N/2 so frame 0 fits.
    const auto bufferLength = outputLength + synthesisHop + windowLength + 1;
    std::vector<std::vector<float>> out (numChannels, std::vector<float> (bufferLength, 0.0f));
    std::vector<float> windowSum (bufferLength, 0.0f);

    std::vector<std::vector<std::complex<float>>> spectra (numChannels, std::vector<std::complex<float>> (fftSize));
    std::vector<std::complex<float>> frame (fftSize);
    std::vector<std::complex<float>> rotation (bins);

    std::vector<double> magnitude (bins), analysisPhase (bins), previousAnalysisPhase (bins, 0.0);
    std::vector<double> synthesisPhase (bins, 0.0), freePhase (bins), frequency (bins);
    std::vector<size_t> owner (bins), peaks;

    for (size_t k = 0; k < bins; ++k)
        frequency[k] = twoPi * (double) k / (double) fftSize;   // radians per sample, refined per frame

    long long previousCentre = 0;

    for (size_t t = 0; t < numFrames; ++t)
    {
        const auto centre = (long long) std::llround ((double) t * analysisHop);

        // --- analysis: zero-phase windowed frame per channel (window centre at index 0) ---
        for (size_t ch = 0; ch < numChannels; ++ch)
        {
            auto& spectrum = spectra[ch];
            std::fill (spectrum.begin(), spectrum.end(), std::complex<float> {});
            const auto* src = input.channels[ch].data();

            for (size_t n = 0; n < windowLength; ++n)
            {
                const auto index = centre - (long long) half + (long long) n;
                if (index >= 0 && index < (long long) inputLength)
                    spectrum[(n + fftSize - half) % fftSize] = src[index] * window[n];
            }

            fft.forward (spectrum.data());
        }

        // --- phase propagation on the mid signal ---
        for (size_t k = 0; k < bins; ++k)
        {
            std::complex<float> mid {};
            for (size_t ch = 0; ch < numChannels; ++ch)
                mid += spectra[ch][k];

            magnitude[k] = std::abs (mid);
            analysisPhase[k] = std::arg (mid);
        }

        if (t == 0)
        {
            synthesisPhase = analysisPhase;
        }
        else
        {
            const auto hop = (double) (centre - previousCentre);   // the actual analysis hop, in samples

            for (size_t k = 0; k < bins; ++k)
            {
                // Measured frequency: expected phase advance plus the wrapped deviation from it.
                // With a zero hop (huge stretches) there is nothing to measure; keep the last value.
                if (hop > 0.0)
                {
                    const auto nominal = twoPi * (double) k / (double) fftSize;
                    const auto deviation = wrapPhase (analysisPhase[k] - previousAnalysisPhase[k] - nominal * hop);
                    frequency[k] = nominal + deviation / hop;
                }

                freePhase[k] = synthesisPhase[k] + frequency[k] * (double) synthesisHop;
            }

            // Lock fully while the window still hangs over the start of the sample. Those
            // frames are lopsided, which leaves the bins of one partial with mismatched phases;
            // unlocked propagation would carry that mismatch (and the cancellation it causes)
            // through the whole note. From the first full frame on, the knob takes over.
            const auto frameLock = previousCentre < (long long) half ? 1.0 : lock;

            if (frameLock > 0.0 && findPeakOwners (magnitude, owner, peaks))
            {
                // Identity phase locking: each bin keeps its analysis phase offset from its peak.
                for (size_t k = 0; k < bins; ++k)
                {
                    const auto p = owner[k];
                    const auto locked = freePhase[p] + (analysisPhase[k] - analysisPhase[p]);
                    synthesisPhase[k] = wrapPhase (freePhase[k] + frameLock * wrapPhase (locked - freePhase[k]));
                }
            }
            else
            {
                for (size_t k = 0; k < bins; ++k)
                    synthesisPhase[k] = wrapPhase (freePhase[k]);
            }
        }

        for (size_t k = 0; k < bins; ++k)
            rotation[k] = std::polar (1.0f, (float) (synthesisPhase[k] - analysisPhase[k]));

        previousAnalysisPhase = analysisPhase;
        previousCentre = centre;

        // --- synthesis: rotate each channel by the same amount, inverse FFT, overlap-add ---
        const auto outStart = t * synthesisHop;
        if (outStart + windowLength > bufferLength)
            break;

        for (size_t ch = 0; ch < numChannels; ++ch)
        {
            for (size_t k = 0; k < bins; ++k)
                frame[k] = spectra[ch][k] * rotation[k];

            for (auto k = bins; k < fftSize; ++k)
                frame[k] = std::conj (frame[fftSize - k]);

            fft.inverse (frame.data());

            auto* dst = out[ch].data() + outStart;
            for (size_t n = 0; n < windowLength; ++n)
                dst[n] += frame[(n + fftSize - half) % fftSize].real() * window[n];
        }

        for (size_t n = 0; n < windowLength; ++n)
            windowSum[outStart + n] += window[n] * window[n];

        if (progress && (t % 32) == 0)
            if (! progress (progressStart + progressScale * (double) t / (double) numFrames))
                return {};
    }

    // Normalise by the summed squared window and trim to the target length.
    AudioData result;
    result.sampleRate = sr;

    for (size_t ch = 0; ch < numChannels; ++ch)
    {
        std::vector<float> channel (outputLength);

        for (size_t i = 0; i < outputLength; ++i)
        {
            const auto w = windowSum[i + half];
            channel[i] = w > 1.0e-3f ? out[ch][i + half] / w : 0.0f;
        }

        result.channels.push_back (std::move (channel));
    }

    if (progress)
        progress (progressStart + progressScale);

    return result;
}

} // namespace plethora
