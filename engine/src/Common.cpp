#include <plethora/Algorithm.h>
#include <plethora/KeyMap.h>

#include <algorithm>
#include <cmath>

namespace plethora
{

float settingValue (const Settings& settings, const ParamSpec& spec)
{
    const auto it = settings.find (spec.id);
    const auto value = it != settings.end() ? it->second : spec.defaultValue;
    return std::clamp (value, spec.minValue, spec.maxValue);
}

const char* modeId (Mode mode)
{
    return mode == Mode::pitchShift ? "pitch" : "stretch";
}

static const ParamSpec minStretchSpec { "min_stretch", "Shortest", "x", 0.25f, 4.0f,  1.0f, 0.01f, true };
static const ParamSpec maxStretchSpec { "max_stretch", "Longest",  "x", 1.0f,  32.0f, 8.0f, 0.01f, true };

std::vector<ParamSpec> modeParameters (Mode mode)
{
    if (mode == Mode::timeStretch)
        return { maxStretchSpec, minStretchSpec };

    return {};
}

std::vector<NoteTarget> noteTargets (Mode mode, const Settings& modeSettings)
{
    std::vector<NoteTarget> targets;
    targets.reserve (numNotes);

    const auto longest  = (double) settingValue (modeSettings, maxStretchSpec);
    const auto shortest = std::min ((double) settingValue (modeSettings, minStretchSpec), longest);

    for (int note = lowestNote; note <= highestNote; ++note)
    {
        NoteTarget t;
        t.note = note;

        if (mode == Mode::pitchShift)
        {
            t.semitones = note - rootNote;
        }
        else
        {
            const auto position = (double) (note - lowestNote) / (double) (numNotes - 1);   // 0 = lowest key
            t.stretch = longest * std::pow (shortest / longest, position);
        }

        targets.push_back (t);
    }

    return targets;
}

} // namespace plethora
