// Browser-only stand-in for RenderManager (plugin/src/RenderManager.cpp).
// Mirrors the shape of RenderManager::getState() and fakes render progress.

const ROOT = 60;
const NOTE_COUNT_SPEC = { id: 'note_count', name: 'Range', unit: 'keys', min: 37, max: 88, default: 49, step: 1, log: false };

// Same as plethora::noteRange (engine/src/Common.cpp).
function noteRange(count) {
  let extra = Math.min(88, Math.max(37, Math.round(count))) - 37;
  const take = (limit) => { const n = Math.min(extra, limit); extra -= n; return n; };
  let lowest = 48;
  let highest = 84;
  lowest -= take(12);
  highest += take(12);
  const to76 = take(15);
  highest += Math.floor(to76 / 2);
  lowest -= to76 - Math.floor(to76 / 2);
  const to88 = take(12);
  highest += Math.min(5, Math.floor(to88 / 2));
  lowest -= to88 - Math.min(5, Math.floor(to88 / 2));
  return { lowest, highest };
}
const NOTE_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
const noteName = (n) => NOTE_NAMES[n % 12] + (Math.floor(n / 12) - 2);

const ALGORITHMS = [
  {
    id: 'wsola',
    name: 'WSOLA',
    category: 'Time-domain',
    description: 'Grain overlap-add with waveform matching. Grainy, stuttery at extreme settings.',
    licence: 'AGPL-3.0-only',
    version: 1,
    params: [
      { id: 'window_ms', name: 'Grain', unit: 'ms', min: 5, max: 200, default: 40, step: 0.1, log: true },
      { id: 'tolerance_ms', name: 'Search', unit: 'ms', min: 0, max: 40, default: 10, step: 0.1, log: false },
    ],
  },
  {
    id: 'soundtouch',
    name: 'SoundTouch',
    category: 'Time-domain',
    description: 'The DJ-software library (WSOLA-style). Sequence = chunk length, Seek = join search, Overlap = crossfade.',
    licence: 'LGPL-2.1',
    version: 1,
    params: [
      { id: 'sequence_ms', name: 'Sequence', unit: 'ms', min: 20, max: 250, default: 90, step: 1, log: true },
      { id: 'seek_ms', name: 'Seek', unit: 'ms', min: 5, max: 60, default: 20, step: 1, log: false },
      { id: 'overlap_ms', name: 'Overlap', unit: 'ms', min: 1, max: 40, default: 8, step: 1, log: false },
    ],
  },
  {
    id: 'cyclic',
    name: 'Cyclic',
    category: 'Time-domain',
    description: 'Vintage-sampler style: fixed cycles, no matching. Metallic buzz on short cycles, stutter on long.',
    licence: 'AGPL-3.0-only',
    version: 1,
    params: [
      { id: 'cycle_ms', name: 'Cycle', unit: 'ms', min: 5, max: 500, default: 60, step: 0.1, log: true },
      { id: 'crossfade', name: 'Crossfade', unit: '%', min: 0, max: 100, default: 20, step: 1, log: false },
    ],
  },
  {
    id: 'phase_vocoder',
    name: 'Phase Vocoder',
    category: 'Frequency-domain',
    description: 'FFT resynthesis. Smooth, smeared stretches; Lock holds partials together (less phasey).',
    licence: 'AGPL-3.0-only',
    version: 1,
    params: [
      { id: 'window_ms', name: 'Window', unit: 'ms', min: 10, max: 250, default: 80, step: 0.1, log: true },
      { id: 'phase_lock', name: 'Lock', unit: '%', min: 0, max: 100, default: 100, step: 1, log: false },
    ],
  },
  {
    id: 'pghi',
    name: 'PGHI',
    category: 'Frequency-domain',
    description: 'Phase-gradient heap integration. Clean, coherent stretches with sharper transients than a phase vocoder.',
    licence: 'AGPL-3.0-only',
    version: 1,
    params: [
      { id: 'window_ms', name: 'Window', unit: 'ms', min: 10, max: 250, default: 80, step: 0.1, log: true },
      { id: 'tolerance_db', name: 'Floor', unit: 'dB', min: -120, max: -40, default: -100, step: 1, log: false },
    ],
  },
  {
    id: 'paulstretch',
    name: 'Paulstretch',
    category: 'Frequency-domain',
    description: 'Random-phase FFT smear for extreme stretches. Turns anything into an ambient drone.',
    licence: 'AGPL-3.0-only',
    version: 1,
    maxStretch: 128, // Algorithm::maxStretch(); the plugin itself only sends the resulting modeParams
    params: [
      { id: 'window_ms', name: 'Window', unit: 'ms', min: 20, max: 2000, default: 250, step: 1, log: true },
    ],
  },
  {
    id: 'sinusoidal',
    name: 'Sinusoidal Model',
    category: 'Frequency-domain',
    description: 'Tracks partials and resynthesises them, plus a noise layer (SMS). Pure on tonal sounds, watery on noise.',
    licence: 'AGPL-3.0-only',
    version: 1,
    params: [
      { id: 'window_ms', name: 'Window', unit: 'ms', min: 20, max: 200, default: 60, step: 0.1, log: true },
      { id: 'max_partials', name: 'Partials', unit: '', min: 4, max: 200, default: 60, step: 1, log: true },
      { id: 'floor_db', name: 'Floor', unit: 'dB', min: -100, max: -30, default: -70, step: 0.1, log: false },
      { id: 'noise_pct', name: 'Noise', unit: '%', min: 0, max: 100, default: 100, step: 1, log: false },
    ],
  },
  {
    id: 'rubberband_r3',
    name: 'Rubber Band R3',
    category: 'Frequency-domain',
    description: 'Rubber Band Library, finer engine. Multi-resolution phase vocoder: clean and natural. Formants apply to pitch mode.',
    licence: 'GPL-2.0-or-later',
    version: 1,
    params: [
      { id: 'window', name: 'Window', unit: '', min: 0, max: 1, default: 0, step: 1, log: false, choices: ['Standard', 'Short'] },
      { id: 'formants', name: 'Formants', unit: '', min: 0, max: 1, default: 0, step: 1, log: false, choices: ['Shifted', 'Preserved'] },
      { id: 'stereo', name: 'Stereo', unit: '', min: 0, max: 1, default: 0, step: 1, log: false, choices: ['Apart', 'Together'] },
    ],
  },
];

const MODE_PARAMS = {
  pitch: [],
  stretch: [
    { id: 'max_stretch', name: 'Longest', unit: 'x', min: 1, max: 32, default: 8, step: 0.01, log: true },
    { id: 'min_stretch', name: 'Shortest', unit: 'x', min: 0.25, max: 4, default: 1, step: 0.01, log: true },
  ],
};

const defaults = (params) => Object.fromEntries(params.map((p) => [p.id, p.default]));

export function createMockBackend() {
  const listeners = new Map();
  const s = {
    sample: null,
    mode: 'pitch',
    algorithm: 'wsola',
    algorithmSettings: Object.fromEntries(ALGORITHMS.map((a) => [a.id, defaults(a.params)])),
    modeSettings: { pitch: {}, stretch: defaults(MODE_PARAMS.stretch) },
    noteCount: NOTE_COUNT_SPEC.default,
    // rendered[key] = Set of notes, key = mode + settings
    rendered: {},
    rendering: null, // { key, queue, progress: Map }
    error: '',
  };

  // Like the plugin: the range is part of a stretch render's settings, not a pitch render's.
  const key = (mode = s.mode) =>
    JSON.stringify([mode, s.algorithm, s.algorithmSettings[s.algorithm], modeSettings(mode),
                    mode === 'stretch' ? s.noteCount : null]);

  const readyIn = (mode) => {
    const done = s.rendered[key(mode)] ?? new Set();
    return targets(mode).filter((t) => done.has(t.note)).length;
  };

  // Like the plugin: the Longest knob's limit comes from the algorithm; stored values are clamped on use.
  const maxStretch = () => ALGORITHMS.find((a) => a.id === s.algorithm)?.maxStretch ?? 32;
  const modeParams = (mode) => (mode === 'stretch'
    ? MODE_PARAMS.stretch.map((p) => (p.id === 'max_stretch' ? { ...p, max: maxStretch() } : p))
    : []);
  const modeSettings = (mode) => (mode === 'stretch'
    ? { ...s.modeSettings.stretch, max_stretch: Math.min(s.modeSettings.stretch.max_stretch, maxStretch()) }
    : {});

  const targets = (mode = s.mode) => {
    const ms = modeSettings('stretch');
    const longest = ms.max_stretch;
    const shortest = Math.min(ms.min_stretch, longest);
    const { lowest, highest } = noteRange(s.noteCount);
    const list = [];
    for (let n = lowest; n <= highest; n++) {
      const pos = (n - lowest) / (highest - lowest);
      list.push({
        note: n,
        semitones: mode === 'pitch' ? n - ROOT : 0,
        stretch: mode === 'stretch' ? longest * Math.pow(shortest / longest, pos) : 1,
      });
    }
    return list;
  };

  const getState = () => {
    const done = s.rendered[key()] ?? new Set();
    const r = s.rendering && s.rendering.key === key() ? s.rendering : null;
    const dur = s.sample?.durationSec ?? 0;

    const notes = targets().map((t) => {
      let status = done.has(t.note) ? 'ready' : 'missing';
      let progress = status === 'ready' ? 1 : 0;
      if (r && !done.has(t.note)) {
        status = r.progress.has(t.note) ? 'rendering' : 'queued';
        progress = r.progress.get(t.note) ?? 0;
      }
      return {
        ...t,
        name: noteName(t.note),
        durationSec: dur * (s.mode === 'stretch' ? t.stretch : 1),
        status,
        progress,
      };
    });

    const readyCount = notes.filter((n) => n.status === 'ready').length;
    const est = s.sample
      ? targets().reduce((a, t) => a + dur * 44100 * 2 * 4 * (s.mode === 'stretch' ? t.stretch : 1), 0)
      : 0;
    const diskBytes = Object.values(s.rendered).reduce((a, set) => a + set.size * 3.5e5, 0);

    return {
      sample: s.sample,
      mode: s.mode,
      algorithm: s.algorithm,
      algorithms: ALGORITHMS,
      algorithmSettings: s.algorithmSettings[s.algorithm],
      modeParams: modeParams(s.mode),
      modeSettings: modeSettings(s.mode),
      notes,
      modeReady: { pitch: readyIn('pitch'), stretch: readyIn('stretch') },
      status: !s.sample ? 'empty' : r ? 'rendering' : readyCount === notes.length ? 'ready' : 'needsRender',
      progress: notes.reduce((a, n) => a + n.progress, 0) / notes.length,
      readyCount,
      totalNotes: notes.length,
      rootNote: ROOT,
      noteCount: s.noteCount,
      noteCountSpec: NOTE_COUNT_SPEC,
      estimateBytes: est,
      diskBytes,
      folder: 'Documents\\Plethora Sampler\\Renders\\demo-loop\\' + s.mode,
      error: s.error,
    };
  };

  const emit = () => (listeners.get('plethoraState') ?? []).forEach((fn) => fn(getState()));

  const cancel = () => {
    if (s.rendering) clearInterval(s.rendering.timer);
    s.rendering = null;
  };

  const render = () => {
    if (!s.sample || s.rendering) return;
    const k = key();
    const done = (s.rendered[k] ??= new Set());
    const queue = targets().map((t) => t.note).filter((n) => !done.has(n));
    const progress = new Map();
    const timer = setInterval(() => {
      for (let i = 0; i < 4 && queue.length; i++) if (!progress.has(queue[i])) progress.set(queue[i], 0);
      for (const [note, p] of progress) {
        const next = p + 0.12 + Math.random() * 0.1;
        if (next >= 1) {
          progress.delete(note);
          queue.splice(queue.indexOf(note), 1);
          done.add(note);
        } else progress.set(note, next);
      }
      if (!queue.length) cancel();
      emit();
    }, 80);
    s.rendering = { key: k, queue, progress, timer };
  };

  const peaks = Array.from({ length: 560 }, (_, x) => {
    const t = (x % 140) / 140;
    return Math.min(1, Math.exp(-t * 5) * (0.6 + 0.4 * Math.abs(Math.sin(x * 0.7))));
  });

  const actions = {
    getState,
    loadSample: () => {
      cancel();
      s.sample = { name: 'demo-loop', durationSec: 2.4, sampleRate: 44100, channels: 2, peaks };
    },
    setMode: (m) => { cancel(); s.mode = m; },
    setAlgorithm: (id) => { cancel(); s.algorithm = id; },
    setSetting: (id, value) => {
      cancel();
      if (id in s.algorithmSettings[s.algorithm]) s.algorithmSettings[s.algorithm][id] = value;
      else s.modeSettings[s.mode][id] = value;
    },
    setNoteCount: (n) => { cancel(); s.noteCount = Math.min(88, Math.max(37, Math.round(n))); },
    render,
    cancelRender: cancel,
    purge: () => { cancel(); s.rendered = {}; },
    openFolder: () => console.info('[mock] open folder'),
    noteOn: (n) => setActive(n, true),
    noteOff: (n) => setActive(n, false),
  };

  const active = new Set();
  const setActive = (n, on) => {
    on ? active.add(n) : active.delete(n);
    (listeners.get('activeNotes') ?? []).forEach((fn) => fn([...active]));
  };

  return {
    async call(name, ...args) {
      const result = actions[name]?.(...args);
      if (name !== 'getState') emit();
      return result ?? true;
    },
    subscribe(eventId, fn) {
      if (!listeners.has(eventId)) listeners.set(eventId, []);
      listeners.get(eventId).push(fn);
      return () => listeners.set(eventId, listeners.get(eventId).filter((f) => f !== fn));
    },
  };
}
