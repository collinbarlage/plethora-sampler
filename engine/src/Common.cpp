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
static ParamSpec maxStretchSpec (double maxStretch)
{
    return { "max_stretch", "Longest", "x", 1.0f, (float) std::max (1.0, maxStretch), 8.0f, 0.01f, true };
}

std::vector<ParamSpec> modeParameters (Mode mode, double maxStretch)
{
    if (mode == Mode::timeStretch)
        return { maxStretchSpec (maxStretch), minStretchSpec };

    return {};
}

NoteRange noteRange (int noteCount)
{
    // Grow from the 37-key range (48..84) in the order real keyboards do:
    // down to C (49 keys), up to C (61), then out on both sides to 76 and 88.
    auto extra = std::clamp (noteCount, minNoteCount, maxNoteCount) - minNoteCount;
    NoteRange r { 48, 84 };

    const auto take = [&extra] (int limit) { const auto n = std::min (extra, limit); extra -= n; return n; };

    r.lowest  -= take (12);                       // 49: 36..84
    r.highest += take (12);                       // 61: 36..96

    const auto to76 = take (15);                  // 76: 28..103
    r.highest += to76 / 2;
    r.lowest  -= to76 - to76 / 2;

    const auto to88 = take (12);                  // 88: 21..108
    r.highest += std::min (5, to88 / 2);
    r.lowest  -= to88 - std::min (5, to88 / 2);

    return r;
}

std::vector<NoteTarget> noteTargets (Mode mode, const Settings& modeSettings, NoteRange range, double maxStretch)
{
    std::vector<NoteTarget> targets;
    targets.reserve ((size_t) range.count());

    const auto longest  = (double) settingValue (modeSettings, maxStretchSpec (maxStretch));
    const auto shortest = std::min ((double) settingValue (modeSettings, minStretchSpec), longest);

    for (int note = range.lowest; note <= range.highest; ++note)
    {
        NoteTarget t;
        t.note = note;

        if (mode == Mode::pitchShift)
        {
            t.semitones = note - rootNote;
        }
        else
        {
            const auto position = (double) (note - range.lowest) / (double) (range.count() - 1);   // 0 = lowest key
            t.stretch = longest * std::pow (shortest / longest, position);
        }

        targets.push_back (t);
    }

    return targets;
}

} // namespace plethora
