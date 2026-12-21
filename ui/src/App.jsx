import { useEffect, useRef, useState } from 'react';
import { ParamKnob, SettingKnob } from './components/Knob.jsx';
import { ParamToggle } from './components/ToggleSwitch.jsx';
import Display from './components/Display.jsx';
import Keyboard from './components/Keyboard.jsx';
import { inPlugin } from './juce/params.js';
import { call, useActiveNotes, usePlethoraState } from './juce/backend.js';

// Design size; must match PlethoraEditor::designWidth/designHeight in C++.
const DESIGN_W = 1120;
const DESIGN_H = 720;

// Mirror the parameter layout in PluginProcessor.cpp; used only in the browser preview.
const LEVEL_MOCK = {
  properties: { start: -60, end: 6, skew: 2, interval: 0.1, name: 'Level', label: 'dB' },
  defaultValue: -6,
};
const ATTACK_MOCK = {
  properties: { start: 0, end: 2000, skew: 0.3, interval: 0.1, name: 'Attack', label: 'ms' },
  defaultValue: 2,
};
const RELEASE_MOCK = {
  properties: { start: 5, end: 5000, skew: 0.3, interval: 0.1, name: 'Release', label: 'ms' },
  defaultValue: 150,
};

const POLY_MOCK = { properties: { name: 'Poly' }, defaultValue: true };

const formatMs = (v) => (v >= 1000 ? (v / 1000).toFixed(2) : v.toFixed(v < 10 ? 1 : 0));
const unitMs = (v) => (v >= 1000 ? 's' : 'ms');

function formatBytes(bytes) {
  if (!bytes) return '0 MB';
  if (bytes >= 1e9) return (bytes / 1e9).toFixed(2) + ' GB';
  return (bytes / 1e6).toFixed(bytes >= 1e8 ? 0 : 1) + ' MB';
}

function useStageScale() {
  const [scale, setScale] = useState(1);
  useEffect(() => {
    const update = () => setScale(Math.min(window.innerWidth / DESIGN_W, window.innerHeight / DESIGN_H));
    update();
    window.addEventListener('resize', update);
    return () => window.removeEventListener('resize', update);
  }, []);
  return scale;
}

const Screw = ({ className }) => <div className={`screw ${className}`} />;

/** Two-step purge: first click arms it, second click within 3 s moves renders to the Recycle Bin. */
function PurgeButton({ disabled }) {
  const [armed, setArmed] = useState(false);
  const timer = useRef(null);

  useEffect(() => () => clearTimeout(timer.current), []);

  const click = () => {
    if (!armed) {
      setArmed(true);
      timer.current = setTimeout(() => setArmed(false), 3000);
      return;
    }
    clearTimeout(timer.current);
    setArmed(false);
    call('purge');
  };

  return (
    <button className={`pad pad-small ${armed ? 'pad-danger' : ''}`} disabled={disabled} onClick={click}
            title="Move this sample's renders to the Recycle Bin">
      {armed ? 'CONFIRM?' : 'PURGE'}
    </button>
  );
}

// Sections of the algorithm list, in this order; any other category is listed after them.
const CATEGORY_ORDER = ['Time-domain', 'Frequency-domain'];

function groupAlgorithms(list) {
  const categories = [...CATEGORY_ORDER, ...new Set(list.map((a) => a.category).filter((c) => !CATEGORY_ORDER.includes(c)))];
  return categories
    .map((category) => ({ category, items: list.filter((a) => a.category === category) }))
    .filter((g) => g.items.length > 0);
}

/** LCD that opens a list of algorithms grouped by category; ◀ ▶ step through the same order. */
function AlgorithmSelector({ state, disabled }) {
  const [open, setOpen] = useState(false);
  const rootRef = useRef(null);

  const groups = groupAlgorithms(state.algorithms);
  const ordered = groups.flatMap((g) => g.items);
  const index = Math.max(0, ordered.findIndex((a) => a.id === state.algorithm));
  const current = ordered[index];

  const choose = (id) => {
    setOpen(false);
    if (id !== state.algorithm) call('setAlgorithm', id);
  };
  const step = (d) => choose(ordered[(index + d + ordered.length) % ordered.length].id);

  useEffect(() => {
    if (!open) return undefined;
    const onPointer = (e) => { if (!rootRef.current?.contains(e.target)) setOpen(false); };
    const onKey = (e) => { if (e.key === 'Escape') setOpen(false); };
    document.addEventListener('pointerdown', onPointer);
    document.addEventListener('keydown', onKey);
    return () => {
      document.removeEventListener('pointerdown', onPointer);
      document.removeEventListener('keydown', onKey);
    };
  }, [open]);

  useEffect(() => { if (disabled) setOpen(false); }, [disabled]);

  return (
    <div className="algo-selector" ref={rootRef}>
      <button className="nudge" disabled={disabled || ordered.length < 2} onClick={() => step(-1)}>◀</button>
      <button className={`algo-lcd ${open ? 'algo-lcd-open' : ''}`} disabled={disabled}
              onClick={() => setOpen((o) => !o)} aria-haspopup="listbox" aria-expanded={open}>
        <span className="algo-name">{current.name}</span>
        <span className="algo-meta">{current.category} · v{current.version} · {current.licence}</span>
        <span className="algo-caret">{open ? '▴' : '▾'}</span>
      </button>
      <button className="nudge" disabled={disabled || ordered.length < 2} onClick={() => step(1)}>▶</button>

      {open && (
        <div className="algo-menu" role="listbox">
          {groups.map((g) => (
            <div key={g.category} className="algo-group">
              <div className="silkscreen algo-group-title">{g.category}</div>
              {g.items.map((a) => (
                <button key={a.id} role="option" aria-selected={a.id === state.algorithm}
                        className={`algo-option ${a.id === state.algorithm ? 'selected' : ''}`}
                        onClick={() => choose(a.id)}>
                  <span className={`mode-led ${a.id === state.algorithm ? 'on' : ''}`} />
                  <span className="algo-option-name">{a.name}</span>
                  <span className="algo-option-desc">{a.description}</span>
                </button>
              ))}
            </div>
          ))}
        </div>
      )}
    </div>
  );
}

export default function App() {
  const scale = useStageScale();
  const state = usePlethoraState();
  const activeNotes = useActiveNotes();

  if (!state) return <div className="viewport" />;

  const rendering = state.status === 'rendering';
  const hasSample = !!state.sample;
  const algorithm = state.algorithms.find((a) => a.id === state.algorithm) ?? state.algorithms[0];
  const setSetting = (id, value) => call('setSetting', id, value);

  return (
    <div className="viewport">
      <div className="panel" style={{ width: DESIGN_W, height: DESIGN_H, transform: `scale(${scale})` }}>
        <Screw className="tl" /><Screw className="tr" /><Screw className="bl" /><Screw className="br" />

        <header className="panel-header">
          <div className="brand">
            <span className="brand-name">PLETHORA</span>
            <span className="silkscreen brand-sub">TIME / PITCH SAMPLER</span>
          </div>
          <div className="header-right">
            {!inPlugin && <span className="silkscreen preview-tag">BROWSER PREVIEW</span>}
            <div className="mode-buttons">
              {['pitch', 'stretch'].map((m) => {
                const selected = state.mode === m;
                return (
                  <button key={m} className={`pad mode-pad ${selected ? 'pressed' : ''}`}
                          disabled={rendering} onClick={() => call('setMode', m)}
                          title={`${state.modeReady?.[m] ?? 0}/${state.totalNotes} notes rendered`}>
                    <span className={`mode-led ${selected ? 'on' : ''}`} />
                    {m === 'pitch' ? 'PITCH' : 'STRETCH'}
                    <span className="mode-count">{state.modeReady?.[m] ?? 0}/{state.totalNotes}</span>
                  </button>
                );
              })}
            </div>
          </div>
        </header>

        <section className="row">
          <Display state={state} />

          <div className="section sample-section">
            <div className="silkscreen section-title">SAMPLE</div>
            <div className="sample-controls">
              <div className="pad-grid">
                <button className="pad pad-small" disabled={rendering} onClick={() => call('loadSample')}>LOAD</button>
                {rendering ? (
                  <button className="pad pad-small led-pad" onClick={() => call('cancelRender')}>
                    <span className="mode-led on" />CANCEL
                  </button>
                ) : (
                  <button
                    className="pad pad-small led-pad"
                    disabled={!hasSample || state.status === 'ready'}
                    onClick={() => call('render')}
                  >
                    <span className={`mode-led ${state.status === 'needsRender' ? 'on blink' : ''}`} />RENDER
                  </button>
                )}
                <button className="pad pad-small" disabled={!hasSample} onClick={() => call('openFolder')}
                        title={state.folder}>
                  FOLDER
                </button>
                <PurgeButton disabled={!hasSample || rendering || !state.diskBytes} />
              </div>
              <div className="sample-info lcd-text">
                <div><span>THIS RENDER</span><span>{hasSample ? '≈ ' + formatBytes(state.estimateBytes) : '—'}</span></div>
                <div><span>ON DISK</span><span>{hasSample ? formatBytes(state.diskBytes) : '—'}</span></div>
              </div>
            </div>
            <SettingKnob spec={state.noteCountSpec} value={state.noteCount} size={84} disabled={rendering}
                         onCommit={(_, value) => call('setNoteCount', value)} />
          </div>
        </section>

        <section className="row controls-row">
          <div className="section algo-section">
            <div className="silkscreen section-title">ALGORITHM</div>
            <AlgorithmSelector state={state} disabled={rendering} />
            <div className="algo-description" title={algorithm.description}>{algorithm.description}</div>
            <div className="settings-knobs">
              {algorithm.params.map((spec) => (
                <SettingKnob key={spec.id} spec={spec} value={state.algorithmSettings[spec.id]}
                             onCommit={setSetting} disabled={rendering} />
              ))}
              {state.modeParams.length > 0 && <div className="knob-divider" />}
              {state.modeParams.map((spec) => (
                <SettingKnob key={spec.id} spec={spec} value={state.modeSettings[spec.id]}
                             onCommit={setSetting} disabled={rendering} />
              ))}
            </div>
          </div>

          <div className="section output-section">
            <div className="silkscreen section-title">OUTPUT</div>
            <ParamToggle paramId="poly" offLabel="MONO" onLabel="POLY" mock={POLY_MOCK} />
            <div className="output-knobs">
              <ParamKnob paramId="level" label="LEVEL" mock={LEVEL_MOCK} size={92} />
              <ParamKnob paramId="attack" label="ATTACK" mock={ATTACK_MOCK} size={92} format={formatMs} unit={unitMs} />
              <ParamKnob paramId="release" label="RELEASE" mock={RELEASE_MOCK} size={92} format={formatMs} unit={unitMs} />
            </div>
          </div>
        </section>

        <section className="section keyboard-section">
          <div className="silkscreen section-title">
            KEYS · {state.notes[0]?.name}–{state.notes[state.notes.length - 1]?.name} · {state.status === 'ready' ? 'READY TO PLAY' : 'RENDER TO PLAY'}
          </div>
          <Keyboard notes={state.notes} activeNotes={activeNotes} mode={state.mode} rootNote={state.rootNote} />
        </section>
      </div>
    </div>
  );
}
