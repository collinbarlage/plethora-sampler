#include "SoundTouchAlgorithm.h"

#include <SoundTouch.h>

#include <algorithm>
#include <cmath>

namespace plethora
{

namespace
{
    const ParamSpec sequenceSpec { "sequence_ms", "Sequence", "ms", 20.0f, 250.0f, 90.0f, 1.0f, true };
    const ParamSpec seekSpec     { "seek_ms",     "Seek",     "ms", 5.0f,  60.0f,  20.0f, 1.0f, false };
    const ParamSpec overlapSpec  { "overlap_ms",  "Overlap",  "ms", 1.0f,  40.0f,  8.0f,  1.0f, false };

    constexpr size_t blockFrames = 8192;
}

std::vector<ParamSpec> SoundTouchAlgorithm::parameters() const
{
    return { sequenceSpec, seekSpec, overlapSpec };
}

AudioData SoundTouchAlgorithm::render (const AudioData& input, const RenderRequest& request, const ProgressCallback& progress) const
{
    const auto numChannels = input.numChannels();
    const auto inputLength = input.numFrames();

    if (numChannels == 0 || inputLength == 0)
        return input;

    const auto stretching = request.mode == Mode::timeStretch;

    if (stretching ? request.stretchFactor <= 0.0 : std::abs (request.semitones) < 1.0e-9)
        return input;

    soundtouch::SoundTouch st;
    st.setSampleRate ((unsigned int) std::lround (input.sampleRate));
    st.setChannels ((unsigned int) numChannels);
    st.setSetting (SETTING_USE_QUICKSEEK, 0);
    st.setSetting (SETTING_USE_AA_FILTER, 1);
    st.setSetting (SETTING_SEQUENCE_MS,   (int) std::lround (settingValue (request.settings, sequenceSpec)));
    st.setSetting (SETTING_SEEKWINDOW_MS, (int) std::lround (settingValue (request.settings, seekSpec)));
    st.setSetting (SETTING_OVERLAP_MS,    (int) std::lround (settingValue (request.settings, overlapSpec)));

    if (stretching)
        st.setTempo (1.0 / request.stretchFactor);   // tempo 0.5 = half speed = twice as long
    else
        st.setPitchSemiTones (request.semitones);

    const auto targetLength = stretching ? (size_t) std::llround ((double) inputLength * request.stretchFactor)
                                         : inputLength;

    std::vector<float> interleaved (blockFrames * numChannels);
    std::vector<float> collected;
    collected.reserve ((targetLength + blockFrames) * numChannels);

    const auto drain = [&]
    {
        for (;;)
        {
            const auto received = st.receiveSamples (interleaved.data(), (unsigned int) blockFrames);
            if (received == 0)
                break;
            collected.insert (collected.end(), interleaved.begin(), interleaved.begin() + (long long) (received * numChannels));
        }
    };

    for (size_t start = 0; start < inputLength; start += blockFrames)
    {
        const auto frames = std::min (blockFrames, inputLength - start);

        for (size_t i = 0; i < frames; ++i)
            for (size_t ch = 0; ch < numChannels; ++ch)
                interleaved[i * numChannels + ch] = input.channels[ch][start + i];

        st.putSamples (interleaved.data(), (unsigned int) frames);
        drain();

        if (progress && ! progress (0.98 * (double) (start + frames) / (double) inputLength))
            return {};
    }

    st.flush();   // pushes the tail out, padded with silence
    drain();

    // SoundTouch's length is right to within a sequence; trim or pad to the exact target.
    AudioData output;
    output.sampleRate = input.sampleRate;
    output.channels.assign (numChannels, std::vector<float> (targetLength, 0.0f));

    const auto available = std::min (targetLength, collected.size() / numChannels);
    for (size_t i = 0; i < available; ++i)
        for (size_t ch = 0; ch < numChannels; ++ch)
            output.channels[ch][i] = collected[i * numChannels + ch];

    if (progress)
        progress (1.0);

    return output;
}

} // namespace plethora
