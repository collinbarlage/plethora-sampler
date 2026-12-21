#pragma once

// Maps MIDI notes to render targets.
//
// Both modes cover the same key range, set by the note count (37..88, default 49).
// Each count picks a contiguous range that matches a real keyboard at the standard
// sizes: 37 = MIDI 48..84, 49 = 36..84, 61 = 36..96, 76 = 28..103, 88 = 21..108.
//   Pitch mode:   C3 (60) is the original pitch; each key is one semitone.
//                 Every render has the same length as the source.
//   Stretch mode: every key has the source's pitch; length changes per key.
//                 The lowest key is the longest (max stretch), the highest the shortest
//                 (min stretch), spaced evenly on a log scale.

#include "Algorithm.h"

namespace plethora
{

inline constexpr int rootNote         = 60;   // C3
inline constexpr int minNoteCount     = 37;
inline constexpr int maxNoteCount     = 88;
inline constexpr int defaultNoteCount = 49;
inline constexpr double defaultMaxStretch = 32.0;   // Algorithm::maxStretch() default

struct NoteRange
{
    int lowest = 48;
    int highest = 84;

    int count() const noexcept                { return highest - lowest + 1; }
    bool contains (int note) const noexcept   { return note >= lowest && note <= highest; }
};

/** The key range for a note count (clamped to minNoteCount..maxNoteCount). */
NoteRange noteRange (int noteCount);

struct NoteTarget
{
    int note = rootNote;
    double semitones = 0.0;   // pitch mode
    double stretch = 1.0;     // stretch mode (output length / input length)
};

/** Settings that belong to a mode rather than an algorithm (e.g. the stretch range). */
std::vector<ParamSpec> modeParameters (Mode mode, double maxStretch = defaultMaxStretch);

/** One target per note of the range, lowest to highest. */
std::vector<NoteTarget> noteTargets (Mode mode, const Settings& modeSettings, NoteRange range,
                                     double maxStretch = defaultMaxStretch);

const char* modeId (Mode mode);   // "pitch" / "stretch"

} // namespace plethora
