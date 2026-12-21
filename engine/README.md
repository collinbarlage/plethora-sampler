# engine

The offline render engine: time-stretch and pitch-shift algorithms, and (later) the render cache.

- `include/plethora/Algorithm.h`: the interface every algorithm implements.
- `algorithms/<id>/`: one folder per algorithm (none yet).

No JUCE in this folder, so the command-line tools in `tools/` and the tests can link it without the plugin.

Planned first tier: WSOLA, phase vocoder (with phase locking), Signalsmith Stretch. The full list is in the top-level README.
