#pragma once

#include <plethora/Algorithm.h>

namespace plethora
{

/**
    WSOLA: Waveform Similarity Overlap-Add (Verhelst & Roelands, 1993).

    Cuts the input into Hann-windowed grains and overlap-adds them at a fixed
    output hop. For each grain it searches a small window (the tolerance) for the
    input position whose waveform best continues the previous grain, which keeps
    the phase coherent. At extreme stretches the grains audibly repeat, giving the
    grainy, stuttering texture typical of DJ-player key lock.

    Pitch shift = stretch by the pitch ratio, then resample back to the original
    length.
*/
class Wsola final : public Algorithm
{
public:
    std::string id() const override          { return "wsola"; }
    std::string name() const override        { return "WSOLA"; }
    std::string category() const override    { return "Time-domain"; }
    std::string description() const override { return "Grain overlap-add with waveform matching. Grainy, stuttery at extreme settings."; }
    int version() const override             { return 1; }
    std::string licence() const override     { return "AGPL-3.0-only"; }
    bool supports (Mode) const override      { return true; }

    std::vector<ParamSpec> parameters() const override;

    AudioData render (const AudioData& input,
                      const RenderRequest& request,
                      const ProgressCallback& progress) const override;

    /** The stretch itself; exposed for tests. `progressScale` maps 0..1 into the caller's range. */
    static AudioData stretch (const AudioData& input, double factor, double windowMs, double toleranceMs,
                              const ProgressCallback& progress, double progressStart = 0.0, double progressScale = 1.0);
};

} // namespace plethora
