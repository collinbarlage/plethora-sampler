#pragma once

#include <plethora/Algorithm.h>

namespace plethora
{

/**
    Sinusoidal modelling: McAulay & Quatieri (1986) partial tracking, plus the
    noise ("stochastic") layer of Serra & Smith's SMS (1990).

    Analysis, once per render, at the source's own timing:
      1. FFT frames; the loudest spectral peaks (up to Partials, no quieter than
         Floor below the frame's loudest) give a frequency, amplitude and phase each.
      2. Peaks are linked frame to frame into tracks (partials) by nearest frequency.
         Tracks shorter than a few frames are treated as noise, not partials.
      3. What is left once the partials are cut out of the spectrum is the residual;
         its coarse spectral envelope (about 1/6 octave bands) is kept per frame.

    Synthesis builds new audio from that description, so time and pitch are free:
      - every partial is an oscillator gliding between its analysed frequencies and
        amplitudes, placed at the stretched time and at the shifted frequency;
      - the noise layer is filtered noise following the residual envelope.

    Pitch shift scales the frequencies directly (no stretch-and-resample), so the
    length stays exactly the same. Partials that would pass Nyquist fade out.

    Stereo: partials are found on the mid signal, each channel keeps its own level
    and phase offset per partial, and both channels' noise shares its random phases.

    Sounds very clean on tonal material; on noisy or busy material the partials turn
    into watery, whistling "birdies", which is the classic sinusoidal-model sound.
*/
class SinusoidalModel final : public Algorithm
{
public:
    std::string id() const override          { return "sinusoidal"; }
    std::string name() const override        { return "Sinusoidal Model"; }
    std::string category() const override    { return "Frequency-domain"; }
    std::string description() const override { return "Tracks partials and resynthesises them, plus a noise layer (SMS). Pure on tonal sounds, watery on noise."; }
    int version() const override             { return 1; }
    std::string licence() const override     { return "AGPL-3.0-only"; }
    bool supports (Mode) const override      { return true; }

    std::vector<ParamSpec> parameters() const override;

    AudioData render (const AudioData& input,
                      const RenderRequest& request,
                      const ProgressCallback& progress) const override;

    struct Options
    {
        double windowMs = 60.0;
        int maxPartials = 60;
        double floorDb = -70.0;     // peaks quieter than this, relative to the frame's loudest, are ignored
        double noiseLevel = 1.0;    // 0..1, level of the noise layer
    };

    /** Analysis + resynthesis; exposed for tests. `timeFactor` scales length,
        `frequencyFactor` scales every frequency (2 = an octave up). */
    static AudioData process (const AudioData& input, double timeFactor, double frequencyFactor,
                              const Options& options, const ProgressCallback& progress);
};

} // namespace plethora
