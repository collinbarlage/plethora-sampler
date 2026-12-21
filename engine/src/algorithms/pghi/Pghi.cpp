#include "Pghi.h"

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
    const ParamSpec windowSpec { "window_ms",    "Window", "ms", 10.0f,   250.0f, 80.0f,   0.1f, true };
    const ParamSpec floorSpec  { "tolerance_db", "Floor",  "dB", -120.0f, -40.0f, -100.0f, 1.0f, false };

    constexpr double pi = 3.14159265358979323846;
    constexpr double twoPi = 2.0 * pi;

    // Hann ~ Gaussian exp(-pi t^2 / (lambda N^2)) with lambda = 0.25645 (Prusa et al.);
    // as exp(-t^2 / (2 sigma^2)) that is sigma^2 = lambda N^2 / (2 pi).
    constexpr double hannLambda = 0.25645;

    // Overlap of the output frames. PGHI needs more than a phase vocoder; 8 is the
    // papers' recommendation for good quality.
    constexpr size_t overlap = 8;

    inline double wrapPhase (double x)
    {
        return x - twoPi * std::round (x / twoPi);
    }

    /** Analysis of one frame: per-channel spectra, plus log-magnitude and phase of their sum (mid). */
    struct Frame
    {
        long long centre = 0;
        std::vector<std::vector<std::complex<float>>> spectra;
        std::vector<double> logMagnitude, phase;
    };

    /** Small deterministic generator, so a render is identical every time (the cache relies on it). */
    struct Random
    {
        uint32_t state = 0x9e3779b9u;

        double phase()
        {
            state ^= state << 13; state ^= state >> 17; state ^= state << 5;
            return ((double) state / 4294967296.0) * twoPi - pi;
        }
    };

    struct HeapEntry
    {
        double logMagnitude;
        size_t bin;
        bool previousFrame;

        bool operator< (const HeapEntry& other) const noexcept   { return logMagnitude < other.logMagnitude; }
    };
}

std::vector<ParamSpec> Pghi::parameters() const
{
    return { windowSpec, floorSpec };
}

AudioData Pghi::render (const AudioData& input, const RenderRequest& request, const ProgressCallback& progress) const
{
    const auto windowMs    = (double) settingValue (request.settings, windowSpec);
    const auto toleranceDb = (double) settingValue (request.settings, floorSpec);

    if (request.mode == Mode::timeStretch)
        return stretch (input, request.stretchFactor, windowMs, toleranceDb, progress);

    return pitchShiftByStretching (input, request.semitones, progress,
                                   [&] (double ratio, const ProgressCallback& p) { return stretch (input, ratio, windowMs, toleranceDb, p); });
}

AudioData Pghi::stretch (const AudioData& input, double factor, double windowMs, double toleranceDb,
                         const ProgressCallback& progress)
{
    const auto numChannels = input.numChannels();
    const auto inputLength = input.numFrames();

    if (numChannels == 0 || inputLength == 0 || factor <= 0.0)
        return input;

    // Window length N (a multiple of the overlap), synthesis hop Hs = N / overlap,
    // analysis hop Ha = Hs / factor. The FFT is the next power of two (zero-padded).
    const auto sr = input.sampleRate;
    const auto windowLength = (size_t) std::max (256.0, std::round (windowMs * sr / 1000.0 / (double) overlap) * (double) overlap);
    const auto half = windowLength / 2;
    const auto synthesisHop = windowLength / overlap;
    const auto analysisHop = (double) synthesisHop / factor;

    const Fft fft (Fft::nextPowerOfTwo (windowLength));
    const auto fftSize = fft.size();
    const auto bins = fftSize / 2 + 1;
    const auto binSpacing = twoPi / (double) fftSize;   // radians per sample between bins

    const auto sigma2 = hannLambda * (double) windowLength * (double) windowLength / twoPi;
    const auto logTolerance = toleranceDb / 20.0 * std::log (10.0);   // dB -> natural log of a magnitude ratio
    constexpr double logSilence = -27.6;                                // log (1e-12)

    const auto outputLength = (size_t) std::llround ((double) inputLength * factor);
    const auto numFrames = outputLength / synthesisHop + 2;

    std::vector<float> window (windowLength);
    for (size_t n = 0; n < windowLength; ++n)
        window[n] = (float) (0.5 - 0.5 * std::cos (twoPi * (double) n / (double) windowLength));

    const auto analyse = [&] (size_t t, Frame& frame)
    {
        frame.centre = (long long) std::llround ((double) t * analysisHop);
        frame.spectra.resize (numChannels);
        frame.logMagnitude.resize (bins);
        frame.phase.resize (bins);

        for (size_t ch = 0; ch < numChannels; ++ch)
        {
            auto& spectrum = frame.spectra[ch];
            spectrum.assign (fftSize, {});
            const auto* src = input.channels[ch].data();

            // Zero-phase: the window centre goes to index 0.
            for (size_t n = 0; n < windowLength; ++n)
            {
                const auto index = frame.centre - (long long) half + (long long) n;
                if (index >= 0 && index < (long long) inputLength)
                    spectrum[(n + fftSize - half) % fftSize] = src[index] * window[n];
            }

            fft.forward (spectrum.data());
        }

        for (size_t k = 0; k < bins; ++k)
        {
            std::complex<float> mid {};
            for (size_t ch = 0; ch < numChannels; ++ch)
                mid += frame.spectra[ch][k];

            const auto magnitude = (double) std::abs (mid);
            frame.logMagnitude[k] = magnitude > 1.0e-12 ? std::log (magnitude) : logSilence;
            frame.phase[k] = std::arg (mid);
        }
    };

    // Frame t is centred on output sample t*Hs; buffers are offset by N/2 so frame 0 fits.
    const auto bufferLength = outputLength + synthesisHop + windowLength + 1;
    std::vector<std::vector<float>> out (numChannels, std::vector<float> (bufferLength, 0.0f));
    std::vector<float> windowSum (bufferLength, 0.0f);

    Frame previous, current, next;
    analyse (0, current);
    analyse (1, next);

    std::vector<double> synthesisPhase (bins), newPhase (bins);
    std::vector<double> frequency (bins), previousFrequency (bins);   // instantaneous, radians per sample
    std::vector<double> groupDelay (bins);                            // d(phase)/d(frequency), samples
    std::vector<char> significant (bins), done (bins);
    std::vector<std::complex<float>> frame (fftSize), rotation (bins);
    std::vector<HeapEntry> heap;   // max-heap on log-magnitude (std::push_heap / pop_heap)
    heap.reserve (2 * bins + 8);
    const auto push = [&heap] (HeapEntry e) { heap.push_back (e); std::push_heap (heap.begin(), heap.end()); };
    Random random;

    for (size_t t = 0; t < numFrames; ++t)
    {
        if (t == 0)
        {
            synthesisPhase = current.phase;   // start exactly where the input starts
        }
        else
        {
            // --- phase gradients ---
            // Along time: instantaneous frequency from the analysis phase (as in a phase vocoder).
            const auto hop = (double) (current.centre - previous.centre);
            for (size_t k = 0; k < bins; ++k)
            {
                const auto nominal = binSpacing * (double) k;
                frequency[k] = hop > 0.0 ? nominal + wrapPhase (current.phase[k] - previous.phase[k] - nominal * hop) / hop
                                         : previousFrequency[k];
            }

            if (t == 1)
                previousFrequency = frequency;

            // Along frequency: group delay from how the log-magnitude changes over time
            // (exact for a Gaussian window): d(phase)/d(omega) = -sigma^2 * d(log|X|)/dt.
            // Clamped to the window: anything further out is measurement noise at the edges.
            const auto span = (double) (next.centre - previous.centre);
            for (size_t k = 0; k < bins; ++k)
                groupDelay[k] = span > 0.0 ? std::clamp (-sigma2 * (next.logMagnitude[k] - previous.logMagnitude[k]) / span,
                                                         -(double) half, (double) half)
                                           : 0.0;

            // --- heap integration ---
            // Bins within the tolerance of the loudest (this frame or the last) get integrated
            // phases; quieter ones get random phase.
            auto loudest = logSilence;
            for (size_t k = 0; k < bins; ++k)
                loudest = std::max ({ loudest, current.logMagnitude[k], previous.logMagnitude[k] });

            const auto threshold = std::max (loudest + logTolerance, logSilence + 1.0);
            size_t remaining = 0;

            for (size_t k = 0; k < bins; ++k)
            {
                significant[k] = current.logMagnitude[k] > threshold ? 1 : 0;
                done[k] = 0;
                remaining += (size_t) significant[k];
            }

            heap.clear();
            for (size_t k = 0; k < bins; ++k)
                if (previous.logMagnitude[k] > threshold)
                    push ({ previous.logMagnitude[k], k, true });

            const auto integrateInTime = [&] (size_t k)
            {
                newPhase[k] = synthesisPhase[k] + (double) synthesisHop * 0.5 * (previousFrequency[k] + frequency[k]);
                done[k] = 1;
                --remaining;
                push ({ current.logMagnitude[k], k, false });
            };

            while (remaining > 0)
            {
                if (heap.empty())
                {
                    // Nothing connects to what is left (e.g. a new sound): start from its loudest bin.
                    size_t best = bins;
                    for (size_t k = 0; k < bins; ++k)
                        if (significant[k] && ! done[k] && (best == bins || current.logMagnitude[k] > current.logMagnitude[best]))
                            best = k;

                    integrateInTime (best);
                    continue;
                }

                std::pop_heap (heap.begin(), heap.end());
                const auto entry = heap.back();
                heap.pop_back();
                const auto k = entry.bin;

                if (entry.previousFrame)
                {
                    if (significant[k] && ! done[k])
                        integrateInTime (k);
                    continue;
                }

                // Spread to the neighbouring bins of this frame along frequency.
                for (const auto j : { k - 1, k + 1 })
                {
                    if (j >= bins || ! significant[j] || done[j])   // k - 1 wraps past 0 to a huge value
                        continue;

                    const auto direction = j > k ? 1.0 : -1.0;
                    newPhase[j] = newPhase[k] + direction * binSpacing * 0.5 * (groupDelay[k] + groupDelay[j]);
                    done[j] = 1;
                    --remaining;
                    push ({ current.logMagnitude[j], j, false });
                }
            }

            for (size_t k = 0; k < bins; ++k)
                synthesisPhase[k] = wrapPhase (significant[k] ? newPhase[k] : random.phase());

            previousFrequency = frequency;
        }

        for (size_t k = 0; k < bins; ++k)
            rotation[k] = std::polar (1.0f, (float) (synthesisPhase[k] - current.phase[k]));

        // --- synthesis: rotate each channel by the same amount, inverse FFT, overlap-add ---
        const auto outStart = t * synthesisHop;

        for (size_t ch = 0; ch < numChannels; ++ch)
        {
            for (size_t k = 0; k < bins; ++k)
                frame[k] = current.spectra[ch][k] * rotation[k];

            for (auto k = bins; k < fftSize; ++k)
                frame[k] = std::conj (frame[fftSize - k]);

            fft.inverse (frame.data());

            auto* dst = out[ch].data() + outStart;
            for (size_t n = 0; n < windowLength; ++n)
                dst[n] += frame[(n + fftSize - half) % fftSize].real() * window[n];
        }

        for (size_t n = 0; n < windowLength; ++n)
            windowSum[outStart + n] += window[n] * window[n];

        // Slide the three-frame window along: previous <- current <- next <- frame t + 2.
        std::swap (previous, current);
        std::swap (current, next);
        analyse (t + 2, next);

        if (progress && (t % 32) == 0)
            if (! progress ((double) t / (double) numFrames))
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
        progress (1.0);

    return result;
}

} // namespace plethora
