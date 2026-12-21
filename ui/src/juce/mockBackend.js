// Browser-only stand-in for RenderManager (plugin/src/RenderManager.cpp).
// Mirrors the shape of RenderManager::getState() and fakes render progress.

const LOWEST = 48;
const HIGHEST = 84;
const ROOT = 60;
const NOTE_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
const noteName = (n) => NOTE_NAMES[n % 12] + (Math.floor(n / 12) - 2);

const ALGORITHMS = [
  {
    id: 'wsola',
    name: 'WSOLA',
    description: 'Grain overlap-add with waveform matching. Grainy, stuttery at extreme settings.',
    licence: 'AGPL-3.0-only',
    version: 1,
    params: [
      { id: 'window_ms', name: 'Grain', unit: 'ms', min: 5, max: 200, default: 40, step: 0.1, log: true },
      { id: 'tolerance_ms', name: 'Search', unit: 'ms', min: 0, max: 40, default: 10, step: 0.1, log: false },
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
    algorithmSettings: { wsola: defaults(ALGORITHMS[0].params) },
    modeSettings: { pitch: {}, stretch: defaults(MODE_PARAMS.stretch) },
    // rendered[key] = Set of notes, key = mode + settings
    rendered: {},
    rendering: null, // { key, queue, progress: Map }
    error: '',
  };

  const key = (mode = s.mode) =>
    JSON.stringify([mode, s.algorithm, s.algorithmSettings[s.algorithm], s.modeSettings[mode]]);

  const targets = (mode = s.mode) => {
    const ms = s.modeSettings.stretch;
    const longest = ms.max_stretch;
    const shortest = Math.min(ms.min_stretch, longest);
    const list = [];
    for (let n = LOWEST; n <= HIGHEST; n++) {
      const pos = (n - LOWEST) / (HIGHEST - LOWEST);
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
      modeParams: MODE_PARAMS[s.mode],
      modeSettings: s.modeSettings[s.mode],
      notes,
      modeReady: {
        pitch: (s.rendered[key('pitch')] ?? new Set()).size,
        stretch: (s.rendered[key('stretch')] ?? new Set()).size,
      },
      status: !s.sample ? 'empty' : r ? 'rendering' : readyCount === notes.length ? 'ready' : 'needsRender',
      progress: notes.reduce((a, n) => a + n.progress, 0) / notes.length,
      readyCount,
      totalNotes: notes.length,
      rootNote: ROOT,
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
