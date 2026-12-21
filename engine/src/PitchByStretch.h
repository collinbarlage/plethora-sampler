#pragma once

#include <plethora/Algorithm.h>

#include <functional>

namespace plethora
{

/** A stretch of `input` by `ratio`; reports its own progress as 0..1 through `progress`. */
using StretchFunction = std::function<AudioData (double ratio, const ProgressCallback& progress)>;

/**
    Pitch shift for algorithms that only know how to stretch: stretch by the pitch
    ratio (2^(semitones/12)), then resample back to the input's length, which plays
    it that much faster. Returns the input unchanged at 0 semitones, and empty
    AudioData if cancelled.
*/
AudioData pitchShiftByStretching (const AudioData& input, double semitones,
                                  const ProgressCallback& progress, const StretchFunction& stretch);

} // namespace plethora
