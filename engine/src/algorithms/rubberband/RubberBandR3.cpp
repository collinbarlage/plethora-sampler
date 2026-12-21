#include "RubberBandR3.h"

#include <rubberband/RubberBandStretcher.h>

#include <algorithm>
#include <cmath>

namespace plethora
{

namespace
{
    const ParamSpec windowSpec  = choiceParameter ("window",   "Window",   { "Standard", "Short" },     0);
    const ParamSpec formantSpec = choiceParameter ("formants", "Formants", { "Shifted", "Preserved" },  0);
    const ParamSpec stereoSpec  = choiceParameter ("stereo",   "Stereo",   { "Apart", "Together" },     0);

    constexpr size_t blockFrames = 4096;
    constexpr double studyShare = 0.1;   // progress spent in the study pass
}

std::vector<ParamSpec> RubberBandR3::parameters() const
{
    return { windowSpec, formantSpec, stereoSpec };
}

AudioData RubberBandR3::render (const AudioData& input, const RenderRequest& request, const ProgressCallback& progress) const
{
    using Stretcher = RubberBand::RubberBandStretcher;

    const auto numChannels = input.numChannels();
    const auto inputLength = input.numFrames();

    if (numChannels == 0 || inputLength == 0)
        return input;

    const auto stretching = request.mode == Mode::timeStretch;

    if (stretching ? request.stretchFactor <= 0.0 : std::abs (request.semitones) < 1.0e-9)
        return input;

    const auto timeRatio  = stretching ? request.stretchFactor : 1.0;
    const auto pitchScale = stretching ? 1.0 : std::pow (2.0, request.semitones / 12.0);

    Stretcher::Options options = Stretcher::OptionProcessOffline
                               | Stretcher::OptionEngineFiner
                               | Stretcher::OptionThreadingNever      // the render pool already runs notes in parallel
                               | Stretcher::OptionPitchHighQuality;

    if (choiceIndex (request.settings, windowSpec) == 1)  options |= Stretcher::OptionWindowShort;
    if (choiceIndex (request.settings, formantSpec) == 1) options |= Stretcher::OptionFormantPreserved;
    if (choiceIndex (request.settings, stereoSpec) == 1)  options |= Stretcher::OptionChannelsTogether;

    Stretcher stretcher ((size_t) std::lround (input.sampleRate), numChannels, options, timeRatio, pitchScale);
    stretcher.setExpectedInputDuration (inputLength);
    stretcher.setMaxProcessSize (blockFrames);

    std::vector<const float*> in (numChannels);

    const auto feed = [&] (size_t start)
    {
        for (size_t ch = 0; ch < numChannels; ++ch)
            in[ch] = input.channels[ch].data() + start;
        return std::min (blockFrames, inputLength - start);
    };

    // Offline mode reads the whole input once first, so it can plan the stretch.
    for (size_t start = 0; start < inputLength; start += blockFrames)
    {
        const auto frames = feed (start);
        stretcher.study (in.data(), frames, start + frames >= inputLength);

        if (progress && ! progress (studyShare * (double) (start + frames) / (double) inputLength))
            return {};
    }

    const auto targetLength = stretching ? (size_t) std::llround ((double) inputLength * timeRatio) : inputLength;

    AudioData output;
    output.sampleRate = input.sampleRate;
    output.channels.assign (numChannels, std::vector<float> (targetLength + blockFrames, 0.0f));

    size_t written = 0;
    std::vector<float*> out (numChannels);

    // Offline mode compensates its own latency, so output starts at sample 0.
    const auto drain = [&]
    {
        for (;;)
        {
            const auto available = stretcher.available();
            if (available <= 0)
                return available;   // 0 = needs more input, -1 = finished

            const auto room = targetLength + blockFrames - written;
            if (room == 0)
                return -1;          // longer than expected; the rest is trimmed anyway

            for (size_t ch = 0; ch < numChannels; ++ch)
                out[ch] = output.channels[ch].data() + written;

            written += stretcher.retrieve (out.data(), std::min ((size_t) available, room));
        }
    };

    for (size_t start = 0; start < inputLength; start += blockFrames)
    {
        const auto frames = feed (start);
        stretcher.process (in.data(), frames, start + frames >= inputLength);
        drain();

        if (progress && ! progress (studyShare + (1.0 - studyShare) * 0.98 * (double) (start + frames) / (double) inputLength))
            return {};
    }

    // With threading off, the final process() call has produced everything; the drain
    // above has collected it (Rubber Band's own command-line tool stops the same way).

    // Rubber Band is exact to within a few samples; trim or zero-pad to the target length.
    for (auto& channel : output.channels)
        channel.resize (targetLength);

    if (progress)
        progress (1.0);

    return output;
}

} // namespace plethora
