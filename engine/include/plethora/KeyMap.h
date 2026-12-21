#pragma once

// Maps MIDI notes to render targets.
//
// Both modes cover the same 3 octaves, C2..C5 (MIDI 48..84, 37 notes):
//   Pitch mode:   C3 (60) is the original pitch; each key is one semitone (-12..+24).
//                 Every render has the same length as the source.
//   Stretch mode: every key has the source's pitch; length changes per key.
//                 The lowest key is the longest (max stretch), the highest the shortest
//                 (min stretch), spaced evenly on a log scale.

#include "Algorithm.h"

namespace plethora
{

inline constexpr int lowestNote  = 48;   // C2
inline constexpr int highestNote = 84;   // C5
inline constexpr int rootNote    = 60;   // C3
inline constexpr int numNotes    = highestNote - lowestNote + 1;

struct NoteTarget
{
    int note = rootNote;
    double semitones = 0.0;   // pitch mode
    double stretch = 1.0;     // stretch mode (output length / input length)
};

/** Settings that belong to a mode rather than an algorithm (e.g. the stretch range). */
std::vector<ParamSpec> modeParameters (Mode mode);

/** One target per note, lowestNote..highestNote. */
std::vector<NoteTarget> noteTargets (Mode mode, const Settings& modeSettings);

const char* modeId (Mode mode);   // "pitch" / "stretch"

} // namespace plethora
