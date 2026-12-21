#pragma once

#include <plethora/Algorithm.h>

namespace plethora
{

/**
    Cyclic stretch, in the style of vintage hardware samplers.

    Cuts the output into fixed-length cycles. Each cycle copies the input from where
    the play position has got to (advancing by cycle / stretch per cycle) and is
    crossfaded into the next one. Unlike WSOLA there is no search for a matching
    splice point, so the joins land at arbitrary phases:

      - short cycles: the joins repeat fast enough to be heard as a pitch
        (1000 / cycle ms Hz), the metallic "robot" buzz;
      - long cycles: audible repeats, a stuttering echo;
      - Crossfade 0 %: hard splices that click, the rawest sound.

    At a stretch of exactly 1 the cycles line up and the input comes back unchanged.

    Pitch shift = stretch by the pitch ratio, then resample back to the original
    length (so the buzz moves with the pitch, as on the old machines).
*/
class Cyclic final : public Algorithm
{
public:
    std::string id() const override          { return "cyclic"; }
    std::string name() const override        { return "Cyclic"; }
    std::string category() const override    { return "Time-domain"; }
    std::string description() const override { return "Vintage-sampler style: fixed cycles, no matching. Metallic buzz on short cycles, stutter on long."; }
    int version() const override             { return 1; }
    std::string licence() const override     { return "AGPL-3.0-only"; }
    bool supports (Mode) const override      { return true; }

    std::vector<ParamSpec> parameters() const override;

    AudioData render (const AudioData& input,
                      const RenderRequest& request,
                      const ProgressCallback& progress) const override;

    /** The stretch itself; exposed for tests. `crossfade` is 0..1 of the cycle length. */
    static AudioData stretch (const AudioData& input, double factor, double cycleMs, double crossfade,
                              const ProgressCallback& progress);
};

} // namespace plethora
