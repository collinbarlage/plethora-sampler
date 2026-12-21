#pragma once

// Shared interface every time-stretch / pitch-shift algorithm implements.
//
// The renderer, the cache and the UI only ever talk to this interface, so adding
// an algorithm means adding one class and registering it in Registry.cpp; nothing
// else changes. No JUCE here: the engine is also used by command-line tools and tests.

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace plethora
{

enum class Mode
{
    timeStretch,   // change length, keep pitch
    pitchShift     // change pitch, keep length
};

/** Describes one tweakable setting. The UI builds its knobs from these. */
struct ParamSpec
{
    std::string id;          // stable key, stored in the cache manifest, e.g. "window_ms"
    std::string name;        // shown on the panel, e.g. "Window"
    std::string unit;        // e.g. "ms", "x", ""
    float minValue = 0.0f;
    float maxValue = 1.0f;
    float defaultValue = 0.0f;
    float step = 0.0f;       // 0 = continuous
    bool logarithmic = false;
};

using Settings = std::map<std::string, float>;

/** Returns the value of `spec` in `settings`, or its default, clamped to its range. */
float settingValue (const Settings& settings, const ParamSpec& spec);

/** De-interleaved audio, one vector per channel. */
struct AudioData
{
    double sampleRate = 44100.0;
    std::vector<std::vector<float>> channels;

    size_t numChannels() const { return channels.size(); }
    size_t numFrames() const   { return channels.empty() ? 0 : channels.front().size(); }
};

struct RenderRequest
{
    Mode mode = Mode::timeStretch;
    double stretchFactor = 1.0;   // timeStretch: 2.0 = twice as long (half speed)
    double semitones = 0.0;       // pitchShift: +12 = one octave up
    Settings settings;            // values for this algorithm's ParamSpecs; missing = default
};

/** Progress callback, 0..1. Return false to cancel the render. */
using ProgressCallback = std::function<bool (double progress)>;

class Algorithm
{
public:
    virtual ~Algorithm() = default;

    /** Stable identifier used in cache paths and manifests, e.g. "wsola". */
    virtual std::string id() const = 0;

    /** Display name, e.g. "WSOLA". */
    virtual std::string name() const = 0;

    /** Family shown as a section in the UI's algorithm list: "Time-domain" or "Frequency-domain". */
    virtual std::string category() const = 0;

    /** One-line description for the UI. */
    virtual std::string description() const = 0;

    /** Bump whenever output changes for the same input; invalidates cached renders. */
    virtual int version() const = 0;

    /** SPDX licence of the implementation or wrapped library, e.g. "MIT", "AGPL-3.0-only". */
    virtual std::string licence() const = 0;

    virtual bool supports (Mode mode) const = 0;

    virtual std::vector<ParamSpec> parameters() const = 0;

    /** Renders offline. Never called on the audio thread, so it may be slow.
        Returns empty AudioData if cancelled through `progress`. */
    virtual AudioData render (const AudioData& input,
                              const RenderRequest& request,
                              const ProgressCallback& progress) const = 0;
};

} // namespace plethora
