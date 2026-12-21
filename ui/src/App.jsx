import { useEffect, useRef, useState } from 'react';
import { ParamKnob, SettingKnob } from './components/Knob.jsx';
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

function AlgorithmSelector({ state, disabled }) {
  const list = state.algorithms;
  const index = Math.max(0, list.findIndex((a) => a.id === state.algorithm));
  const current = list[index];
  const step = (d) => call('setAlgorithm', list[(index + d + list.length) % list.length].id);

  return (
    <div className="algo-selector">
      <button className="nudge" disabled={disabled || list.length < 2} onClick={() => step(-1)}>◀</button>
      <div className="algo-lcd">
        <div className="algo-name">{current.name}</div>
        <div className="algo-meta">{index + 1}/{list.length} · v{current.version} · {current.licence}</div>
      </div>
      <button className="nudge" disabled={disabled || list.length < 2} onClick={() => step(1)}>▶</button>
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
          <div className="power">
            <span className={`power-led ${state.status === 'ready' ? 'on' : rendering ? 'busy' : ''}`} />
            <span className="silkscreen">
              {state.status === 'ready' ? 'PLAYABLE' : rendering ? 'RENDERING' : 'NOT PLAYABLE'}
            </span>
            {!inPlugin && <span className="silkscreen preview-tag">BROWSER PREVIEW</span>}
          </div>
        </header>

        <section className="row">
          <Display state={state} />

          <div className="section sample-section">
            <div className="silkscreen section-title">SAMPLE</div>
            <div className="pad-grid">
              <button className="pad pad-small" disabled={rendering} onClick={() => call('loadSample')}>LOAD</button>
              {rendering ? (
                <button className="pad pad-small lit" onClick={() => call('cancelRender')}>CANCEL</button>
              ) : (
                <button
                  className={`pad pad-small ${state.status === 'needsRender' ? 'lit' : ''}`}
                  disabled={!hasSample || state.status === 'ready'}
                  onClick={() => call('render')}
                >
                  RENDER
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
        </section>

        <section className="row controls-row">
          <div className="section mode-section">
            <div className="silkscreen section-title">MODE</div>
            {['pitch', 'stretch'].map((m) => {
              const ready = state.modeReady?.[m] ?? 0;
              return (
                <button key={m} className={`pad mode-pad ${state.mode === m ? 'lit' : ''}`}
                        disabled={rendering} onClick={() => call('setMode', m)}>
                  <span className={`mode-led ${ready === state.totalNotes ? 'ready' : ready > 0 ? 'partial' : ''}`} />
                  {m === 'pitch' ? 'PITCH' : 'STRETCH'}
                  <span className="mode-count">{ready}/{state.totalNotes}</span>
                </button>
              );
            })}
          </div>

          <div className="section algo-section">
            <div className="silkscreen section-title">ALGORITHM</div>
            <AlgorithmSelector state={state} disabled={rendering} />
            <div className="algo-description">{algorithm.description}</div>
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
            <div className="output-knobs">
              <ParamKnob paramId="level" label="LEVEL" mock={LEVEL_MOCK} size={92} />
              <ParamKnob paramId="attack" label="ATTACK" mock={ATTACK_MOCK} size={92} format={formatMs} unit={unitMs} />
              <ParamKnob paramId="release" label="RELEASE" mock={RELEASE_MOCK} size={92} format={formatMs} unit={unitMs} />
            </div>
          </div>
        </section>

        <section className="section keyboard-section">
          <div className="silkscreen section-title">
            KEYS · C2–C5 · {state.status === 'ready' ? 'READY TO PLAY' : 'RENDER TO PLAY'}
          </div>
          <Keyboard notes={state.notes} activeNotes={activeNotes} mode={state.mode} rootNote={state.rootNote} />
        </section>
      </div>
    </div>
  );
}
