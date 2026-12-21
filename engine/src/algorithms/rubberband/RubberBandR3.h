#pragma once

#include <plethora/Algorithm.h>

namespace plethora
{

/**
    Rubber Band Library's R3 ("finer") engine (Particular Programs, GPL-2.0-or-later,
    used here under GPLv3 so it combines with the plugin's AGPL-3.0). Built from
    external/rubberband with the library's single-file build: built-in FFT and
    resampler, no threads.

    R3 is a phase vocoder that analyses at several FFT sizes at once and picks per
    frequency band, so it keeps bass smooth and highs and transients sharp. It is
    the cleanest-sounding algorithm here and the slowest.

    It pitch-shifts natively (no stretch-then-resample), which is what makes its
    formant preservation possible.

    Settings are switches (Algorithm.h, ParamSpec::choices):
      Window    Standard (full multi-resolution) / Short (single short window:
                much faster, a little less clean).
      Formants  Shifted (classic pitch shift) / Preserved (keeps the spectral
                envelope, so voices don't go chipmunk). Pitch mode only.
      Stereo    Apart (each channel at full fidelity, wider image) / Together
                (mid-centred, mono compatible).
*/
class RubberBandR3 final : public Algorithm
{
public:
    std::string id() const override          { return "rubberband_r3"; }
    std::string name() const override        { return "Rubber Band R3"; }
    std::string category() const override    { return "Frequency-domain"; }
    std::string description() const override { return "Rubber Band Library, finer engine. Multi-resolution phase vocoder: clean and natural. Formants apply to pitch mode."; }
    int version() const override             { return 1; }
    std::string licence() const override     { return "GPL-2.0-or-later"; }
    bool supports (Mode) const override      { return true; }

    std::vector<ParamSpec> parameters() const override;

    AudioData render (const AudioData& input,
                      const RenderRequest& request,
                      const ProgressCallback& progress) const override;
};

} // namespace plethora
