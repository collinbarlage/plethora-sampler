#pragma once

#include <vector>

namespace plethora
{

/**
    Offline windowed-sinc resampler.

    Produces `outputLength` samples, reading the input at `step` input samples per
    output sample (step 2.0 = twice as fast = one octave up). Low-passes automatically
    when step > 1 so pitching up does not alias.
*/
std::vector<float> resample (const std::vector<float>& input, double step, size_t outputLength);

} // namespace plethora
