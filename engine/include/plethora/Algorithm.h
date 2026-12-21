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

    /** Non-empty = a switch rather than a knob value: the setting is the index of the
        chosen label (0 .. choices.size() - 1). Build these with choiceParameter(). */
    std::vector<std::string> choices;
};

/** A switch setting with named positions, e.g. { "Standard", "Short" }. */
inline ParamSpec choiceParameter (std::string id, std::string name, std::vector<std::string> labels, int defaultIndex)
{
    ParamSpec spec { std::move (id), std::move (name), "", 0.0f, (float) labels.size() - 1.0f, (float) defaultIndex, 1.0f, false };
    spec.choices = std::move (labels);
    return spec;
}

using Settings = std::map<std::string, float>;

/** Returns the value of `spec` in `settings`, or its default, clamped to its range. */
float settingValue (const Settings& settings, const ParamSpec& spec);

/** The chosen position of a choiceParameter() setting. */
inline int choiceIndex (const Settings& settings, const ParamSpec& spec)
{
    return (int) (settingValue (settings, spec) + 0.5f);
}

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

    /** Upper limit of the stretch-mode "Longest" knob. Raise it for algorithms made for
        extreme stretches; renders that long take a lot of disk space and memory. */
    virtual double maxStretch() const { return 32.0; }

    /** Renders offline. Never called on the audio thread, so it may be slow.
        Returns empty AudioData if cancelled through `progress`. */
    virtual AudioData render (const AudioData& input,
                              const RenderRequest& request,
                              const ProgressCallback& progress) const = 0;
};

} // namespace plethora
