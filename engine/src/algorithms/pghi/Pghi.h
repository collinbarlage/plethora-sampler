#pragma once

#include <plethora/Algorithm.h>

namespace plethora
{

/**
    PGHI: Phase-Gradient Heap Integration (Prusa, Balazs & Sondergaard 2017;
    Prusa & Holighaus, "Phase vocoder done right", 2017).

    Like a phase vocoder, it analyses overlapping FFT frames and resynthesises them
    at a different hop. The difference is how the new phases are built. A phase
    vocoder advances each bin on its own, using only its frequency. PGHI also
    knows how phase should change from bin to bin, the "group delay", which a Hann
    (nearly Gaussian) window lets us read off the magnitude's change over time. It
    then fills in each frame starting from its loudest bins and spreads outwards,
    along time and along frequency, always continuing from the strongest bin
    already done (the heap).

    Result: partials stay coherent without a separate phase-locking step, and
    transients stay sharper than with a phase vocoder, because a click's phase
    pattern across frequency is rebuilt rather than smeared.

    Stereo stays coherent: phases are built once on the mid signal and the change
    is applied to every channel. Pitch shift = stretch, then resample.
*/
class Pghi final : public Algorithm
{
public:
    std::string id() const override          { return "pghi"; }
    std::string name() const override        { return "PGHI"; }
    std::string category() const override    { return "Frequency-domain"; }
    std::string description() const override { return "Phase-gradient heap integration. Clean, coherent stretches with sharper transients than a phase vocoder."; }
    int version() const override             { return 1; }
    std::string licence() const override     { return "AGPL-3.0-only"; }
    bool supports (Mode) const override      { return true; }

    std::vector<ParamSpec> parameters() const override;

    AudioData render (const AudioData& input,
                      const RenderRequest& request,
                      const ProgressCallback& progress) const override;

    /** The stretch itself; exposed for tests. `toleranceDb` (negative) is how far below the
        loudest bin a bin still gets its phase integrated; quieter bins get random phase. */
    static AudioData stretch (const AudioData& input, double factor, double windowMs, double toleranceDb,
                              const ProgressCallback& progress);
};

} // namespace plethora
