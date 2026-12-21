#include "SinusoidalModel.h"

#include "../../dsp/Fft.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <memory>
#include <random>

namespace plethora
{

namespace
{
    const ParamSpec windowSpec   { "window_ms",    "Window",   "ms", 20.0f,   200.0f, 60.0f,  0.1f, true };
    const ParamSpec partialsSpec { "max_partials", "Partials", "",   4.0f,    200.0f, 60.0f,  1.0f, true };
    const ParamSpec floorSpec    { "floor_db",     "Floor",    "dB", -100.0f, -30.0f, -70.0f, 0.1f, false };
    const ParamSpec noiseSpec    { "noise_pct",    "Noise",    "%",  0.0f,    100.0f, 100.0f, 1.0f, false };

    constexpr double pi = 3.14159265358979323846;
    constexpr double twoPi = 2.0 * pi;

    constexpr int minTrackFrames = 3;          // shorter tracks are noise, not partials
    constexpr double absoluteFloorDb = -100.0; // peaks below this (dBFS) are never partials
    constexpr double lowestHz = 20.0;
    constexpr double highestHz = 20000.0;
    constexpr double bandsPerOctave = 6.0;     // resolution of the noise envelope
    constexpr double bandsFromHz = 40.0;

    inline double wrapPhase (double x)  { return x - twoPi * std::round (x / twoPi); }

    /** cos(2π·cycles) from a table with linear interpolation; plenty for resynthesis. */
    class CosTable
    {
    public:
        CosTable()
        {
            for (int i = 0; i <= size; ++i)
                table[(size_t) i] = (float) std::cos (twoPi * i / size);
        }

        float operator() (double cycles) const noexcept
        {
            const auto x = (cycles - std::floor (cycles)) * size;
            const auto i = std::min ((int) x, size - 1);
            const auto f = (float) (x - i);
            return table[(size_t) i] + f * (table[(size_t) i + 1] - table[(size_t) i]);
        }

    private:
        static constexpr int size = 4096;
        std::array<float, size + 1> table {};
    };

    const CosTable& cosTable()
    {
        static const CosTable table;
        return table;
    }

    struct Peak
    {
        float frequency = 0;   // radians per sample
        float bin = 0;         // fractional FFT bin
        float midPhase = 0;    // phase of the mid signal at the frame centre
        int track = -1;        // index into tracks, or -1 when not part of a kept track
    };

    struct Frame
    {
        std::vector<Peak> peaks;
        std::vector<float> amplitude;     // peaks.size() * numChannels
        std::vector<float> phaseOffset;   // channel phase minus mid phase, same layout
    };

    struct Track
    {
        int firstFrame = 0;
        std::vector<int> peaks;           // index into frames[firstFrame + i].peaks
        float lastFrequency = 0;
    };

    /** Bands of the noise envelope, as FFT bin ranges [start, end). */
    struct Bands
    {
        std::vector<size_t> start, end;
        std::vector<double> centreBin;

        Bands (size_t bins, double binsPerHz)
        {
            size_t lo = 0;
            auto hz = bandsFromHz;

            while (lo < bins)
            {
                auto hi = std::max (lo + 1, (size_t) std::llround (hz * binsPerHz));
                hi = std::min (hi, bins);
                start.push_back (lo);
                end.push_back (hi);
                centreBin.push_back (0.5 * (double) (lo + hi - 1));
                lo = hi;
                hz *= std::pow (2.0, 1.0 / bandsPerOctave);
            }
        }

        size_t size() const noexcept { return start.size(); }
    };

    class Analysis
    {
    public:
        size_t windowLength = 0, hop = 0, fftSize = 0, bins = 0, numChannels = 0;
        std::vector<float> window;
        std::vector<Frame> frames;
        std::vector<Track> tracks;
        std::vector<float> bandPower;     // frames * numChannels * bands
        std::unique_ptr<Bands> bands;
        double windowEnergy = 0;          // sum of window²

        float* bandsFor (size_t frame, size_t channel)
        {
            return bandPower.data() + (frame * numChannels + channel) * bands->size();
        }

        bool run (const AudioData& input, const SinusoidalModel::Options& options,
                  const ProgressCallback& progress, double progressScale)
        {
            numChannels = input.numChannels();
            const auto length = input.numFrames();
            const auto sr = input.sampleRate;

            windowLength = (size_t) std::max (256.0, std::round (options.windowMs * sr / 1000.0 / 4.0) * 4.0);
            hop = windowLength / 4;
            fftSize = 2 * Fft::nextPowerOfTwo (windowLength);   // 2x zero padding for finer peaks
            bins = fftSize / 2 + 1;

            window.resize (windowLength);
            double windowSum = 0;
            for (size_t n = 0; n < windowLength; ++n)
            {
                window[n] = (float) (0.5 - 0.5 * std::cos (twoPi * (double) n / (double) windowLength));
                windowSum += window[n];
                windowEnergy += (double) window[n] * window[n];
            }

            const auto numFrames = length / hop + 2;
            frames.assign (numFrames, {});
            bands = std::make_unique<Bands> (bins, (double) fftSize / sr);
            bandPower.assign (numFrames * numChannels * bands->size(), 0.0f);

            const Fft fft (fftSize);
            std::vector<std::vector<std::complex<float>>> spectra (numChannels, std::vector<std::complex<float>> (fftSize));
            std::vector<double> midDb (bins);
            std::vector<std::complex<float>> mid (bins);

            const auto lowestBin = (size_t) std::ceil (lowestHz * (double) fftSize / sr);
            const auto highestBin = std::min (bins - 3, (size_t) std::floor (std::min (highestHz, 0.95 * sr / 2.0) * (double) fftSize / sr));
            const auto maxPartials = (size_t) std::max (1, options.maxPartials);
            const auto ampScale = 2.0 / windowSum;   // FFT peak magnitude -> sinusoid amplitude

            const auto analyseFrame = [&] (size_t t)
            {
                const auto centre = (long long) (t * hop);
                const auto half = (long long) windowLength / 2;

                for (size_t ch = 0; ch < numChannels; ++ch)
                {
                    auto& s = spectra[ch];
                    std::fill (s.begin(), s.end(), std::complex<float> {});
                    const auto* src = input.channels[ch].data();

                    for (size_t n = 0; n < windowLength; ++n)
                    {
                        const auto index = centre - half + (long long) n;
                        if (index >= 0 && index < (long long) length)
                            s[(n + fftSize - (size_t) half) % fftSize] = src[index] * window[n];   // zero-phase
                    }

                    fft.forward (s.data());
                }
            };

            // --- pass 1: peaks and tracks -------------------------------------------
            std::vector<int> active;                           // track indices alive at the previous frame
            std::vector<std::pair<double, std::pair<int, int>>> pairs;
            std::vector<size_t> candidates;

            for (size_t t = 0; t < numFrames; ++t)
            {
                analyseFrame (t);

                double maxDb = -400.0;
                for (size_t k = 0; k < bins; ++k)
                {
                    std::complex<float> m {};
                    for (size_t ch = 0; ch < numChannels; ++ch)
                        m += spectra[ch][k];
                    mid[k] = m / (float) numChannels;
                    midDb[k] = 20.0 * std::log10 ((double) std::abs (mid[k]) + 1.0e-12);

                    if (k >= lowestBin && k <= highestBin)
                        maxDb = std::max (maxDb, midDb[k]);
                }

                const auto thresholdDb = std::max (maxDb + options.floorDb,
                                                   absoluteFloorDb + 20.0 * std::log10 (1.0 / ampScale));

                candidates.clear();
                for (auto k = std::max (lowestBin, (size_t) 2); k <= highestBin; ++k)
                    if (midDb[k] > midDb[k - 1] && midDb[k] >= midDb[k + 1] && midDb[k] >= thresholdDb)
                        candidates.push_back (k);

                std::sort (candidates.begin(), candidates.end(), [&] (size_t a, size_t b) { return midDb[a] > midDb[b]; });
                if (candidates.size() > maxPartials)
                    candidates.resize (maxPartials);

                auto& frame = frames[t];
                frame.peaks.reserve (candidates.size());
                frame.amplitude.reserve (candidates.size() * numChannels);
                frame.phaseOffset.reserve (candidates.size() * numChannels);

                for (const auto k : candidates)
                {
                    // Parabolic interpolation of the dB magnitude around the peak.
                    const auto a = midDb[k - 1], b = midDb[k], c = midDb[k + 1];
                    const auto denominator = a - 2.0 * b + c;
                    const auto p = std::abs (denominator) > 1.0e-12 ? std::clamp (0.5 * (a - c) / denominator, -0.5, 0.5) : 0.0;

                    Peak peak;
                    peak.bin = (float) ((double) k + p);
                    peak.frequency = (float) (twoPi * peak.bin / (double) fftSize);
                    peak.midPhase = std::arg (mid[k]);
                    frame.peaks.push_back (peak);

                    for (size_t ch = 0; ch < numChannels; ++ch)
                    {
                        const auto& s = spectra[ch];
                        const auto ca = 20.0 * std::log10 ((double) std::abs (s[k - 1]) + 1.0e-12);
                        const auto cb = 20.0 * std::log10 ((double) std::abs (s[k])     + 1.0e-12);
                        const auto cc = 20.0 * std::log10 ((double) std::abs (s[k + 1]) + 1.0e-12);
                        const auto db = cb + 0.5 * (cc - ca) * p + 0.5 * (ca - 2.0 * cb + cc) * p * p;

                        frame.amplitude.push_back ((float) (ampScale * std::pow (10.0, db / 20.0)));
                        frame.phaseOffset.push_back ((float) wrapPhase (std::arg (s[k]) - peak.midPhase));
                    }
                }

                // Link to the tracks alive in the previous frame: closest frequencies first.
                pairs.clear();
                for (size_t ai = 0; ai < active.size(); ++ai)
                {
                    const auto f0 = (double) tracks[(size_t) active[ai]].lastFrequency;
                    const auto maxDeviation = 0.03 * f0 + 2.0 * twoPi / (double) windowLength;

                    for (size_t pi2 = 0; pi2 < frame.peaks.size(); ++pi2)
                    {
                        const auto d = std::abs ((double) frame.peaks[pi2].frequency - f0);
                        if (d <= maxDeviation)
                            pairs.push_back ({ d, { (int) ai, (int) pi2 } });
                    }
                }

                std::sort (pairs.begin(), pairs.end(), [] (const auto& x, const auto& y) { return x.first < y.first; });

                std::vector<bool> trackTaken (active.size(), false), peakTaken (frame.peaks.size(), false);
                std::vector<int> nextActive;

                for (const auto& [d, ap] : pairs)
                {
                    const auto [ai, pk] = ap;
                    if (trackTaken[(size_t) ai] || peakTaken[(size_t) pk])
                        continue;

                    trackTaken[(size_t) ai] = peakTaken[(size_t) pk] = true;
                    auto& track = tracks[(size_t) active[(size_t) ai]];
                    track.peaks.push_back (pk);
                    track.lastFrequency = frame.peaks[(size_t) pk].frequency;
                    frame.peaks[(size_t) pk].track = active[(size_t) ai];
                    nextActive.push_back (active[(size_t) ai]);
                }

                for (size_t pk = 0; pk < frame.peaks.size(); ++pk)
                {
                    if (peakTaken[pk])
                        continue;

                    Track track;
                    track.firstFrame = (int) t;
                    track.peaks.push_back ((int) pk);
                    track.lastFrequency = frame.peaks[pk].frequency;
                    frame.peaks[pk].track = (int) tracks.size();
                    nextActive.push_back ((int) tracks.size());
                    tracks.push_back (std::move (track));
                }

                active = std::move (nextActive);

                if (progress && (t % 16) == 0)
                    if (! progress (progressScale * 0.5 * (double) t / (double) numFrames))
                        return false;
            }

            // Short tracks are noise: unlink them so their energy stays in the residual.
            for (auto& frame : frames)
                for (auto& peak : frame.peaks)
                    if (peak.track >= 0 && (int) tracks[(size_t) peak.track].peaks.size() < minTrackFrames)
                        peak.track = -1;

            // --- pass 2: residual envelope --------------------------------------------
            // Cut each partial's main lobe (plus a margin) out of the spectrum, bridge the
            // gap linearly, and keep the mean power per band.
            const auto lobe = (size_t) std::ceil (2.5 * (double) fftSize / (double) windowLength) + 1;
            std::vector<bool> removed (bins);
            std::vector<float> magnitude (bins);

            for (size_t t = 0; t < numFrames; ++t)
            {
                analyseFrame (t);
                std::fill (removed.begin(), removed.end(), false);

                for (const auto& peak : frames[t].peaks)
                {
                    if (peak.track < 0)
                        continue;

                    const auto centre = (size_t) std::llround (peak.bin);
                    const auto lo = centre > lobe ? centre - lobe : 0;
                    const auto hi = std::min (bins - 1, centre + lobe);
                    for (auto k = lo; k <= hi; ++k)
                        removed[k] = true;
                }

                for (size_t ch = 0; ch < numChannels; ++ch)
                {
                    for (size_t k = 0; k < bins; ++k)
                        magnitude[k] = std::abs (spectra[ch][k]);

                    for (size_t k = 0; k < bins;)
                    {
                        if (! removed[k]) { ++k; continue; }

                        auto end = k;
                        while (end < bins && removed[end])
                            ++end;

                        const auto left = k > 0 ? magnitude[k - 1] : (end < bins ? magnitude[end] : 0.0f);
                        const auto right = end < bins ? magnitude[end] : left;
                        const auto span = (float) (end - k + 1);

                        for (auto j = k; j < end; ++j)
                            magnitude[j] = left + (right - left) * (float) (j - k + 1) / span;

                        k = end;
                    }

                    auto* power = bandsFor (t, ch);
                    for (size_t b = 0; b < bands->size(); ++b)
                    {
                        double sum = 0;
                        for (auto k = bands->start[b]; k < bands->end[b]; ++k)
                            sum += (double) magnitude[k] * magnitude[k];
                        power[b] = (float) (sum / (double) (bands->end[b] - bands->start[b]));
                    }
                }

                if (progress && (t % 16) == 0)
                    if (! progress (progressScale * (0.5 + 0.5 * (double) t / (double) numFrames)))
                        return false;
            }

            return true;
        }
    };

    /** Adds every kept track to `out`, as oscillators at time*timeFactor and frequency*frequencyFactor. */
    bool synthesisePartials (const Analysis& analysis, double timeFactor, double frequencyFactor,
                             std::vector<std::vector<float>>& out,
                             const ProgressCallback& progress, double progressStart, double progressScale)
    {
        const auto& cosine = cosTable();
        const auto numChannels = analysis.numChannels;
        const auto outputLength = out.front().size();
        const auto frameSpacing = (double) analysis.hop * timeFactor;   // output samples between frames

        struct Point
        {
            double time;
            double cyclesPerSample;
            float amplitude[8];
            float phaseOffset[8];
        };

        std::vector<Point> points;
        const auto channelsHere = std::min<size_t> (numChannels, 8);

        // Partials fade out as they near Nyquist (after a pitch shift up).
        const auto nyquistGain = [] (double cycles) { return std::clamp ((0.49 - cycles) / 0.04, 0.0, 1.0); };

        for (size_t ti = 0; ti < analysis.tracks.size(); ++ti)
        {
            const auto& track = analysis.tracks[ti];
            if ((int) track.peaks.size() < minTrackFrames)
                continue;

            points.clear();

            for (size_t i = 0; i < track.peaks.size(); ++i)
            {
                const auto frameIndex = (size_t) track.firstFrame + i;
                const auto& frame = analysis.frames[frameIndex];
                const auto pk = (size_t) track.peaks[i];

                Point point;
                point.time = (double) frameIndex * frameSpacing;
                point.cyclesPerSample = frame.peaks[pk].frequency * frequencyFactor / twoPi;

                for (size_t ch = 0; ch < channelsHere; ++ch)
                {
                    point.amplitude[ch] = frame.amplitude[pk * numChannels + ch];
                    point.phaseOffset[ch] = frame.phaseOffset[pk * numChannels + ch];
                }

                points.push_back (point);
            }

            // Fade in from silence one frame before the track starts, fade out one frame after it ends.
            auto first = points.front();
            first.time -= frameSpacing;
            std::fill (std::begin (first.amplitude), std::end (first.amplitude), 0.0f);

            auto last = points.back();
            last.time += frameSpacing;
            std::fill (std::begin (last.amplitude), std::end (last.amplitude), 0.0f);

            points.insert (points.begin(), first);
            points.push_back (last);

            // Start the phase so that it matches the analysed phase at the first real frame.
            const auto& firstFrame = analysis.frames[(size_t) track.firstFrame];
            double phase = firstFrame.peaks[(size_t) track.peaks.front()].midPhase / twoPi
                         - points[1].cyclesPerSample * frameSpacing;

            for (size_t j = 0; j + 1 < points.size(); ++j)
            {
                const auto& p0 = points[j];
                const auto& p1 = points[j + 1];
                const auto duration = p1.time - p0.time;
                const auto slope = (p1.cyclesPerSample - p0.cyclesPerSample) / duration;

                const auto startSample = std::max (0.0, std::ceil (p0.time));
                const auto endSample = std::min ((double) outputLength, std::ceil (p1.time));

                const auto g0 = nyquistGain (p0.cyclesPerSample);
                const auto g1 = nyquistGain (p1.cyclesPerSample);

                if (endSample > startSample && (g0 > 0.0 || g1 > 0.0))
                {
                    float phaseStep[8];
                    for (size_t ch = 0; ch < channelsHere; ++ch)
                        phaseStep[ch] = (float) (wrapPhase ((double) p1.phaseOffset[ch] - p0.phaseOffset[ch]) / twoPi);

                    for (auto n = (size_t) startSample; n < (size_t) endSample; ++n)
                    {
                        const auto dt = (double) n - p0.time;
                        const auto alpha = dt / duration;
                        // Exact integral of a linearly gliding frequency.
                        const auto cycles = phase + dt * p0.cyclesPerSample + 0.5 * slope * dt * dt;
                        const auto gain = (float) (g0 + (g1 - g0) * alpha);
                        const auto a = (float) alpha;

                        for (size_t ch = 0; ch < channelsHere; ++ch)
                        {
                            const auto amplitude = p0.amplitude[ch] + a * (p1.amplitude[ch] - p0.amplitude[ch]);
                            const auto offset = p0.phaseOffset[ch] / (float) twoPi + a * phaseStep[ch];
                            out[ch][n] += gain * amplitude * cosine (cycles + (double) offset);
                        }
                    }
                }

                phase += duration * 0.5 * (p0.cyclesPerSample + p1.cyclesPerSample);
                phase -= std::floor (phase);
            }

            if (progress && (ti % 64) == 0)
                if (! progress (progressStart + progressScale * (double) ti / (double) analysis.tracks.size()))
                    return false;
        }

        return true;
    }

    /** Adds the noise layer: random-phase noise shaped by the residual envelope. */
    bool synthesiseNoise (Analysis& analysis, double timeFactor, double frequencyFactor, double level,
                          std::vector<std::vector<float>>& out,
                          const ProgressCallback& progress, double progressStart, double progressScale)
    {
        const auto numChannels = analysis.numChannels;
        const auto outputLength = out.front().size();
        const auto n = analysis.windowLength;
        const auto half = n / 2;
        const auto hop = n / 4;
        const auto& bands = *analysis.bands;
        const auto numBands = bands.size();
        const auto numAnalysisFrames = analysis.frames.size();

        // No zero padding needed here (that was only for finding peaks), so half the analysis size.
        const auto fftSize = analysis.fftSize / 2;
        const auto bins = fftSize / 2 + 1;
        const auto toAnalysisBin = (double) analysis.fftSize / (double) fftSize;

        // Random-phase frames overlap-added at `hop` with the window applied twice
        // (analysis and synthesis) have this much less power than the source noise.
        const auto gain = level * std::sqrt ((double) hop * (double) fftSize) / analysis.windowEnergy;

        // Where each output bin reads the envelope: band position (fractional), in log frequency.
        // A pitch shift moves the envelope with the partials.
        std::vector<int> bandIndex (bins, -1);
        std::vector<float> bandWeight (bins, 0.0f);

        for (size_t k = 1; k + 1 < bins; ++k)
        {
            const auto source = (double) k * toAnalysisBin / frequencyFactor;
            if (source >= (double) (analysis.bins - 1))
                continue;

            if (source <= bands.centreBin.front())
            {
                bandIndex[k] = 0;
                continue;
            }

            size_t b = 0;
            while (b + 2 < numBands && bands.centreBin[b + 1] < source)
                ++b;

            const auto c0 = std::max (bands.centreBin[b], 0.5);
            const auto c1 = std::max (bands.centreBin[b + 1], c0 + 1.0e-6);
            bandIndex[k] = (int) b;
            bandWeight[k] = (float) std::clamp (std::log (source / c0) / std::log (c1 / c0), 0.0, 1.0);
        }

        const Fft fft (fftSize);
        std::vector<std::complex<float>> frame (fftSize);
        std::vector<std::complex<float>> rotation (bins);
        std::vector<std::vector<float>> magnitude (2, std::vector<float> (bins));
        std::vector<float> envelope (numBands);
        std::mt19937 random (0x5eed);   // fixed seed: the same settings always render the same file
        std::uniform_real_distribution<float> uniform (0.0f, (float) twoPi);

        const auto numFrames = outputLength / hop + 2;

        for (size_t s = 0; s < numFrames; ++s)
        {
            // Envelope at the matching source time, interpolated between analysis frames.
            const auto position = std::clamp ((double) (s * hop) / timeFactor / (double) analysis.hop,
                                              0.0, (double) (numAnalysisFrames - 1));
            const auto f0 = (size_t) position;
            const auto f1 = std::min (f0 + 1, numAnalysisFrames - 1);
            const auto mix = (float) (position - (double) f0);

            // One set of random phases for every channel keeps centred noise centred.
            for (size_t k = 0; k < bins; ++k)
                rotation[k] = std::polar (1.0f, uniform (random));

            const auto outStart = (long long) (s * hop) - (long long) half;

            // Two channels per inverse FFT: one in the real part, one in the imaginary part.
            for (size_t ch = 0; ch < numChannels; ch += 2)
            {
                const auto pair = std::min<size_t> (2, numChannels - ch);

                for (size_t c = 0; c < pair; ++c)
                {
                    const auto* e0 = analysis.bandsFor (f0, ch + c);
                    const auto* e1 = analysis.bandsFor (f1, ch + c);
                    for (size_t b = 0; b < numBands; ++b)
                        envelope[b] = std::log (std::max (1.0e-20f, e0[b] + mix * (e1[b] - e0[b])));

                    auto& m = magnitude[c];
                    for (size_t k = 0; k < bins; ++k)
                    {
                        if (bandIndex[k] < 0) { m[k] = 0.0f; continue; }

                        const auto b = (size_t) bandIndex[k];
                        const auto next = std::min (b + 1, numBands - 1);
                        const auto logPower = envelope[b] + bandWeight[k] * (envelope[next] - envelope[b]);
                        m[k] = (float) gain * std::exp (0.5f * logPower);
                    }
                }

                std::fill (frame.begin(), frame.end(), std::complex<float> {});
                const std::complex<float> i1 { 0.0f, 1.0f };

                for (size_t k = 1; k + 1 < bins; ++k)
                {
                    const auto y0 = magnitude[0][k] * rotation[k];
                    const auto y1 = pair > 1 ? magnitude[1][k] * rotation[k] : std::complex<float> {};
                    frame[k] = y0 + i1 * y1;
                    frame[fftSize - k] = std::conj (y0) + i1 * std::conj (y1);
                }

                fft.inverse (frame.data());

                for (size_t i = 0; i < n; ++i)
                {
                    const auto index = outStart + (long long) i;
                    if (index < 0 || index >= (long long) outputLength)
                        continue;

                    const auto v = frame[(i + fftSize - half) % fftSize] * analysis.window[i];
                    out[ch][(size_t) index] += v.real();
                    if (pair > 1)
                        out[ch + 1][(size_t) index] += v.imag();
                }
            }

            if (progress && (s % 32) == 0)
                if (! progress (progressStart + progressScale * (double) s / (double) numFrames))
                    return false;
        }

        return true;
    }
}

std::vector<ParamSpec> SinusoidalModel::parameters() const
{
    return { windowSpec, partialsSpec, floorSpec, noiseSpec };
}

AudioData SinusoidalModel::render (const AudioData& input, const RenderRequest& request, const ProgressCallback& progress) const
{
    Options options;
    options.windowMs    = (double) settingValue (request.settings, windowSpec);
    options.maxPartials = (int) std::lround (settingValue (request.settings, partialsSpec));
    options.floorDb     = (double) settingValue (request.settings, floorSpec);
    options.noiseLevel  = (double) settingValue (request.settings, noiseSpec) / 100.0;

    if (request.mode == Mode::timeStretch)
        return process (input, request.stretchFactor, 1.0, options, progress);

    return process (input, 1.0, std::pow (2.0, request.semitones / 12.0), options, progress);
}

AudioData SinusoidalModel::process (const AudioData& input, double timeFactor, double frequencyFactor,
                                    const Options& options, const ProgressCallback& progress)
{
    if (input.numChannels() == 0 || input.numFrames() == 0 || timeFactor <= 0.0 || frequencyFactor <= 0.0)
        return input;

    constexpr double analysisShare = 0.25, partialShare = 0.5;

    Analysis analysis;
    if (! analysis.run (input, options, progress, analysisShare))
        return {};

    const auto outputLength = (size_t) std::llround ((double) input.numFrames() * timeFactor);
    std::vector<std::vector<float>> out (input.numChannels(), std::vector<float> (outputLength, 0.0f));

    const auto noiseShare = options.noiseLevel > 0.0 ? 1.0 - analysisShare - partialShare : 0.0;

    if (! synthesisePartials (analysis, timeFactor, frequencyFactor, out, progress,
                              analysisShare, 1.0 - analysisShare - noiseShare))
        return {};

    if (options.noiseLevel > 0.0
        && ! synthesiseNoise (analysis, timeFactor, frequencyFactor, options.noiseLevel, out, progress,
                              analysisShare + partialShare, noiseShare))
        return {};

    AudioData result;
    result.sampleRate = input.sampleRate;
    result.channels = std::move (out);

    if (progress)
        progress (1.0);

    return result;
}

} // namespace plethora
