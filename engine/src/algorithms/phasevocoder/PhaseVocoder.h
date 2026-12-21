#pragma once

#include <plethora/Algorithm.h>

namespace plethora
{

/**
    Phase vocoder with adjustable phase locking (Laroche & Dolson, 1999).

    Analyses the input with overlapping FFT frames and resynthesises them at a
    different hop. Each bin's phase is advanced by its measured frequency, so
    pitch is kept while length changes.

    Lock blends between two ways of advancing the phases:
      0 %   classic phase vocoder: every bin on its own. Smooth but phasey and
            "underwater", with soft transients.
      100 % identity phase locking: bins around each spectral peak keep their
            original phase offsets from that peak, so the partials stay coherent.
            Much less phasey.

    Stereo stays coherent: the phase change is computed once on the mid signal
    and applied to every channel, which keeps the original phase differences
    between channels.

    Pitch shift = stretch by the pitch ratio, then resample back to the original
    length.
*/
class PhaseVocoder final : public Algorithm
{
public:
    std::string id() const override          { return "phase_vocoder"; }
    std::string name() const override        { return "Phase Vocoder"; }
    std::string category() const override    { return "Frequency-domain"; }
    std::string description() const override { return "FFT resynthesis. Smooth, smeared stretches; Lock holds partials together (less phasey)."; }
    int version() const override             { return 1; }
    std::string licence() const override     { return "AGPL-3.0-only"; }
    bool supports (Mode) const override      { return true; }

    std::vector<ParamSpec> parameters() const override;

    AudioData render (const AudioData& input,
                      const RenderRequest& request,
                      const ProgressCallback& progress) const override;

    /** The stretch itself; exposed for tests. `lock` is 0..1. `progressScale` maps 0..1 into the caller's range. */
    static AudioData stretch (const AudioData& input, double factor, double windowMs, double lock,
                              const ProgressCallback& progress, double progressStart = 0.0, double progressScale = 1.0);
};

} // namespace plethora
