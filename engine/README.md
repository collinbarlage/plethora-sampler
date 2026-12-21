# engine

The offline render engine: time-stretch and pitch-shift algorithms, and (later) the render cache.

- `include/plethora/Algorithm.h`: the interface every algorithm implements.
- `algorithms/<id>/`: one folder per algorithm (`wsola`, `cyclic`, `phasevocoder`, `sinusoidal`, …).
- `PitchByStretch.cpp`: pitch shift for algorithms that only stretch (stretch, then resample).
- `dsp/`: shared building blocks (a radix-2 FFT).
- `Resampler.cpp`: windowed-sinc resampler used by pitch mode.

No JUCE in this folder, so the command-line tools in `tools/` and the tests can link it without the plugin.

Planned next: Signalsmith Stretch. The full list is in the top-level README.
