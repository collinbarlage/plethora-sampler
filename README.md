# Plethora Sampler

A free, open-source sampler plugin (VST3) built around extreme time-stretching and pitch-shifting.
Instead of processing in real time, it **pre-renders** a sample through many algorithms and settings,
caches the results as WAV files, and plays them back instantly.

- **Stretch mode:** same pitch, different lengths (e.g. ×2, ×4, ×8, ×16).
- **Pitch mode:** same length, different pitches (one render per semitone, playable from MIDI).
- **Many algorithms**, chosen per render: OLA, WSOLA, PSOLA, granular, phase vocoder (plain and phase-locked),
  phase-gradient heap integration, transient-preserving PV, PaulStretch, harmonic-percussive hybrid,
  Signalsmith Stretch, Bungee, SoundTouch, Rubber Band.

Status: **full render-then-play workflow; the algorithms so far:**

| Algorithm | Family | Settings |
|---|---|---|
| WSOLA | Time-domain | Grain, Search |
| SoundTouch | Time-domain | Sequence, Seek, Overlap (the LGPL-2.1 library many DJ apps use; WSOLA-style, pitch via its own rate transposer) |
| Cyclic | Time-domain | Cycle, Crossfade (vintage-sampler style: fixed cycles, no splice matching) |
| Phase Vocoder | Frequency-domain | Window, Lock (0 % = classic phase vocoder, 100 % = Laroche–Dolson identity phase locking) |
| PGHI | Frequency-domain | Window, Floor (bins quieter than this below the loudest get random phase; raise it for a breathier, noisier sound) |
| Paulstretch | Frequency-domain | Window (long frames with random phases: ambient washes and drones; *Longest* goes up to ×128) |
| Sinusoidal Model | Frequency-domain | Window, Partials, Floor, Noise (McAulay–Quatieri partial tracking plus an SMS noise layer; pitch shifts scale the partials directly, no resampling) |
| Rubber Band R3 | Frequency-domain | Window (Standard/Short), Formants (Shifted/Preserved, pitch mode), Stereo (Apart/Together): the Rubber Band Library's "finer" engine, GPL-2.0-or-later. Settings with named positions are switch knobs |


## Quickstart

To rebuild for testing:

```
.\build.cmd -Preset release
```

## How it works

1. **LOAD** a sample (WAV, AIFF, FLAC, OGG, MP3; up to 10 minutes). It is copied into the renders folder.
2. Pick **PITCH** or **STRETCH**, an **algorithm**, and its settings.
3. **RENDER** builds 37 notes, C2–C5, in the background:
   - Pitch: C3 is the original; each key is a semitone (−12 … +24); every note has the source's length.
   - Stretch: every key has the source's pitch; the lowest key is the longest (*Longest*, default ×8,
     up to ×32, or more for algorithms made for it),
     the highest the shortest (*Shortest*, default ×1), spaced on a log scale.
4. When all 37 exist, the instrument becomes **PLAYABLE**: MIDI notes play the renders (memory-mapped,
   so the audio thread never computes anything). Click the on-screen keys to audition.

Each combination of sample + mode + algorithm + settings renders into its own folder, so going back to
earlier settings is instant. **FOLDER** opens the current render folder; **PURGE** (click twice) moves the
current sample's renders to the Recycle Bin.

```
Documents\Plethora Sampler\Renders\<sample>-<hash>\
    source.wav
    pitch\wsola-v1-<settings hash>\manifest.json, 048_C2.wav … 084_C5.wav
    stretch\wsola-v1-<settings hash>\…
```

Files are 32-bit float WAV at the source's sample rate. The UI shows the estimated size before you render:
stretch renders add up fast (37 notes, the longest at up to ×32).

### Adding an algorithm

Implement `plethora::Algorithm` (`engine/include/plethora/Algorithm.h`) in `engine/src/algorithms/<id>/`,
add it to `engine/src/Registry.cpp` and `engine/CMakeLists.txt`. Its `parameters()` become knobs in the UI
automatically, and its `category()` picks the section of the algorithm menu it appears in
(`Time-domain` or `Frequency-domain`; any other name adds a new section), and `maxStretch()` can raise the
*Longest* limit above ×32; bump `version()` whenever its output changes so old renders are not reused.

## Repository layout

```
external/JUCE/     JUCE 9 (git submodule)
external/soundtouch/  SoundTouch 2.4.1 (git submodule, LGPL-2.1)
external/rubberband/  Rubber Band Library 4.0.0 (git submodule, GPL-2.0-or-later, built with its single-file build)
external/webview2/ WebView2 SDK, downloaded by scripts/fetch-webview2.ps1 (not committed)
plugin/            JUCE plugin: processor, editor (WebView host)
engine/            render engine and algorithm interface (no JUCE dependency)
ui/                React + Vite UI, compiled into the plugin binary
prototype/         Python scripts for finding the right sound before writing C++
tools/             command-line renderer and test harness (planned)
scripts/           build helpers
```

## Requirements (Windows)

- Visual Studio 2022 or 2026 with the **Desktop development with C++** workload (includes CMake and Ninja)
- Node.js **20.19+ or 22.12+** (Vite's minimum)
- Git
- Python 3.12 (prototype only)

## Getting started

```powershell
git clone --recurse-submodules <repo-url>
cd plethora-sampler
.\build.cmd
```

`build.cmd` runs `scripts\build.ps1`, which downloads the WebView2 SDK, builds the UI, loads the Visual
Studio build tools and builds the plugin. Options: `-Preset release`, `-Preset ui-dev`, `-SkipUI`
(e.g. `.\build.cmd -Preset release`). The wrapper exists because Windows blocks `.ps1` scripts by default
("running scripts is disabled on this system").

Output:

```
build\debug\plugin\PlethoraSampler_artefacts\Debug\VST3\Plethora Sampler.vst3
build\debug\plugin\PlethoraSampler_artefacts\Debug\Standalone\Plethora Sampler.exe
```

### Testing in FL Studio

1. **Options → Manage plugins → Plugin search paths**: add `build\debug\plugin\PlethoraSampler_artefacts\Debug\VST3`.
2. Click **Find installed plugins**, then add *Plethora Sampler* to the channel rack as an instrument.
3. FL locks the plugin file while it is loaded: remove the plugin (or close FL) before rebuilding.
4. To debug, build Debug and in Visual Studio use **Debug → Attach to Process → FL64.exe**.

The standalone `.exe` is the fastest way to check UI changes without a DAW.

### Self-test

`plethora-selftest` runs the whole pipeline without a DAW: load, render pitch (checks every note's length
and that C4/C2 are an octave up/down), render stretch (checks lengths and pitch), restore a saved session,
and purge. It renders into `%TEMP%\plethora-selftest`, never Documents; its purge step moves that test
render to the Recycle Bin.

```powershell
.\build\debug\tools\PlethoraSelfTest_artefacts\Debug\PlethoraSelfTest.exe
```

### Working on the UI

The UI runs in a normal browser too, with mock parameters and a mock render backend
(`ui/src/juce/mockBackend.js`) that fakes loading and render progress:

```powershell
cd ui
npm run dev        # http://localhost:5173
```

For hot reload *inside* the plugin, build with `.\build.cmd -Preset ui-dev` while `npm run dev`
is running: that build loads the UI from the dev server instead of the embedded copy. Dev-server access is
compiled out of normal builds.

Two channels connect the UI and C++:

- **Automatable parameters** (Level, Attack, Release) use JUCE's `WebSliderRelay` (C++) and
  `getSliderState(id)` (JS), wrapped by `useSliderParam` in `ui/src/juce/params.js`. To add one: add it to
  the layout in `PluginProcessor.cpp`, add a relay and attachment in `PluginEditor.h/.cpp`, then use
  `<ParamKnob paramId=...>`.
- **Render controls** are native functions registered in `PluginEditor.cpp` (`loadSample`, `setMode`,
  `setAlgorithm`, `setSetting`, `render`, `cancelRender`, `purge`, `openFolder`, `noteOn`, `noteOff`) and
  called with `call(name, ...args)` from `ui/src/juce/backend.js`. The render state comes back as a
  `plethoraState` event (`usePlethoraState()`).

### Python prototype

```powershell
py -3.12 -m venv .venv
.venv\Scripts\pip install -r prototype\requirements.txt
.venv\Scripts\python prototype\stretch_compare.py --make-test-signals
.venv\Scripts\python prototype\stretch_compare.py prototype\reference\test_clicks.wav --stretch 2 4 8
```

Put XDJ reference recordings in `prototype/reference/` and compare them with the renders (Sonic Visualiser
is good for side-by-side spectrograms).

## Licence

AGPLv3 (see [LICENSE.md](LICENSE.md)), as required by JUCE's open-source licence. Wrapped libraries keep
their own licences (GPL, LGPL, MIT, MPL), all compatible with AGPLv3. A closed-source or commercial release
would need a commercial JUCE licence.


## TODO:

- Cut self option (monophonic sound)
- grey out UI when unrendered (all blue becomes gray) (keyboard becomes greyed out)
- knob look ? less metalic and shiny?
- remove high frequency artifacts when pitch shifing things lower