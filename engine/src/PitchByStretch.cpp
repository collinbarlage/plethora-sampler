#include "PitchByStretch.h"

#include <plethora/Resampler.h>

#include <cmath>

namespace plethora
{

AudioData pitchShiftByStretching (const AudioData& input, double semitones,
                                  const ProgressCallback& progress, const StretchFunction& stretch)
{
    if (std::abs (semitones) < 1.0e-9)
        return input;

    constexpr double stretchShare = 0.85;   // of the progress bar; resampling is the rest
    const auto ratio = std::pow (2.0, semitones / 12.0);

    auto stretched = stretch (ratio, [&progress] (double p) { return ! progress || progress (stretchShare * p); });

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

} // namespace plethora
