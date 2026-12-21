#pragma once

#include <plethora/Algorithm.h>

namespace plethora
{

/**
    SoundTouch (Olli Parviainen, LGPL-2.1), the library used by many DJ and
    music-player apps for tempo and key lock. Built from external/soundtouch.

    Time-domain: its TDStretch cuts the sound into sequences, searches a seek
    window for the best-matching join (cross-correlation, WSOLA-style) and
    crossfades them over the overlap. Pitch shift uses the library's own path:
    a tempo change plus its rate transposer (cubic interpolation and an
    anti-alias filter).

    The defaults (90 / 20 / 8 ms) are what SoundTouch's automatic settings pick
    for slow-downs of 2x and more, the range this plugin is built for.
*/
class SoundTouchAlgorithm final : public Algorithm
{
public:
    std::string id() const override          { return "soundtouch"; }
    std::string name() const override        { return "SoundTouch"; }
    std::string category() const override    { return "Time-domain"; }
    std::string description() const override { return "The DJ-software library (WSOLA-style). Sequence = chunk length, Seek = join search, Overlap = crossfade."; }
    int version() const override             { return 1; }
    std::string licence() const override     { return "LGPL-2.1"; }
    bool supports (Mode) const override      { return true; }

    std::vector<ParamSpec> parameters() const override;

    AudioData render (const AudioData& input,
                      const RenderRequest& request,
                      const ProgressCallback& progress) const override;
};

} // namespace plethora
