#include "Cyclic.h"

#include "../../PitchByStretch.h"

#include <algorithm>
#include <cmath>

namespace plethora
{

namespace
{
    const ParamSpec cycleSpec     { "cycle_ms",  "Cycle",     "ms", 5.0f, 500.0f, 60.0f, 0.1f, true };
    const ParamSpec crossfadeSpec { "crossfade", "Crossfade", "%",  0.0f, 100.0f, 20.0f, 1.0f, false };

    constexpr double pi = 3.14159265358979323846;
}

std::vector<ParamSpec> Cyclic::parameters() const
{
    return { cycleSpec, crossfadeSpec };
}

AudioData Cyclic::render (const AudioData& input, const RenderRequest& request, const ProgressCallback& progress) const
{
    const auto cycleMs   = (double) settingValue (request.settings, cycleSpec);
    const auto crossfade = (double) settingValue (request.settings, crossfadeSpec) / 100.0;

    if (request.mode == Mode::timeStretch)
        return stretch (input, request.stretchFactor, cycleMs, crossfade, progress);

    return pitchShiftByStretching (input, request.semitones, progress,
                                   [&] (double ratio, const ProgressCallback& p) { return stretch (input, ratio, cycleMs, crossfade, p); });
}

AudioData Cyclic::stretch (const AudioData& input, double factor, double cycleMs, double crossfade,
                           const ProgressCallback& progress)
{
    const auto numChannels = input.numChannels();
    const auto inputLength = input.numFrames();

    if (numChannels == 0 || inputLength == 0 || factor <= 0.0)
        return input;

    // Cycle j covers output [j*C, j*C + C + X): its last X samples fade out while
    // cycle j+1 fades in over the same span. It reads input from j*C/factor onwards.
    const auto cycle = (size_t) std::max (16.0, std::round (cycleMs * input.sampleRate / 1000.0));
    const auto fade = (size_t) std::round (std::clamp (crossfade, 0.0, 1.0) * (double) cycle);
    const auto readHop = (double) cycle / factor;

    const auto outputLength = (size_t) std::llround ((double) inputLength * factor);
    const auto numCycles = outputLength / cycle + 1;

    // Raised-cosine fade-in; the fade-out is its complement, so the two always sum to 1.
    std::vector<float> fadeIn (fade);
    for (size_t n = 0; n < fade; ++n)
        fadeIn[n] = (float) (0.5 - 0.5 * std::cos (pi * ((double) n + 0.5) / (double) fade));

    AudioData result;
    result.sampleRate = input.sampleRate;
    result.channels.assign (numChannels, std::vector<float> (outputLength, 0.0f));

    for (size_t j = 0; j < numCycles; ++j)
    {
        const auto readStart = (size_t) std::llround ((double) j * readHop);
        const auto writeStart = j * cycle;

        for (size_t n = 0; n < cycle + fade; ++n)
        {
            const auto out = writeStart + n;
            if (out >= outputLength)
                break;

            float gain = 1.0f;
            if (n < fade && j > 0)
                gain = fadeIn[n];             // fading in over the previous cycle's tail
            else if (n >= cycle)
                gain = 1.0f - fadeIn[n - cycle];   // tail, fading out under the next cycle

            const auto in = readStart + n;
            if (in >= inputLength || gain == 0.0f)
                continue;

            for (size_t ch = 0; ch < numChannels; ++ch)
                result.channels[ch][out] += gain * input.channels[ch][in];
        }

        if (progress && (j % 64) == 0)
            if (! progress ((double) j / (double) numCycles))
                return {};
    }

    if (progress)
        progress (1.0);

    return result;
}

} // namespace plethora
