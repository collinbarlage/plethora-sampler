#pragma once

#include <plethora/Algorithm.h>

namespace plethora
{

/**
    Paulstretch: extreme time stretching by phase randomisation
    (after Nasca Octavian Paul's method; this is an independent implementation).

    Each long FFT frame keeps its magnitude spectrum but gets random phases, so
    the frames no longer line up with each other at all. Rather than repeating
    or smearing grains, it turns the sound into a stationary wash with the
    same spectrum: chords become drones, drums become noise swells. Made for
    stretches of x8 up to x128 here; at x1 it already sounds blurred.

    Details:
      - Hann analysis window, sine synthesis window at 50 % overlap. Random-phase
        frames are uncorrelated, so they add in power; sine² windows at 50 %
        overlap sum to one, which keeps the level constant.
      - Stereo stays coherent: one random phase per bin is applied relative to
        the mid signal, keeping the original phase differences between channels.
      - The random sequence has a fixed seed, so the same settings always render
        the same file.

    Pitch shift = stretch by the pitch ratio, then resample back to the original length.
*/
class Paulstretch final : public Algorithm
{
public:
    std::string id() const override          { return "paulstretch"; }
    std::string name() const override        { return "Paulstretch"; }
    std::string category() const override    { return "Frequency-domain"; }
    std::string description() const override { return "Random-phase FFT smear for extreme stretches. Turns anything into an ambient drone."; }
    int version() const override             { return 1; }
    std::string licence() const override     { return "AGPL-3.0-only"; }
    bool supports (Mode) const override      { return true; }
    double maxStretch() const override       { return 128.0; }

    std::vector<ParamSpec> parameters() const override;

    AudioData render (const AudioData& input,
                      const RenderRequest& request,
                      const ProgressCallback& progress) const override;

    /** The stretch itself; exposed for tests. Progress is reported as 0..1. */
    static AudioData stretch (const AudioData& input, double factor, double windowMs, const ProgressCallback& progress);
};

} // namespace plethora
