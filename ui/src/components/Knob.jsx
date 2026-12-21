import { useEffect, useId, useRef, useState } from 'react';
import { toNormalised, useSliderParam } from '../juce/params.js';

const SWEEP = 270; // degrees of rotation from min to max

// Number of decimals to show for a step size (floats from C++ arrive as 0.100000001...).
export function decimalsFor(step) {
  if (!step) return 2;
  return Math.min(4, Math.max(0, Math.round(-Math.log10(step))));
}

/**
 * The hardware knob itself: purely presentational.
 * Drag up/down (Shift = fine), wheel, double-click to reset, click the readout to type.
 */
export function KnobControl({
  label, normalised, valueText, unit, size = 150, disabled = false,
  onGestureStart, onChange, onGestureEnd, onReset, onTypeValue, editValue, parseValue = parseFloat,
  wheelStep = null, // normalised change per wheel tick; switches pass one full position
}) {
  const drag = useRef(null);
  const [editing, setEditing] = useState(false);
  const uid = useId().replace(/:/g, '');
  const angle = -SWEEP / 2 + normalised * SWEEP;
  const ledCount = size >= 120 ? 31 : 21;

  const clamp = (n) => Math.min(1, Math.max(0, n));

  const onPointerDown = (e) => {
    if (disabled || e.button !== 0) return;
    e.currentTarget.setPointerCapture(e.pointerId);
    drag.current = { y: e.clientY, start: normalised };
    onGestureStart?.();
  };

  const onPointerMove = (e) => {
    if (!drag.current) return;
    const pixelsForFullRange = e.shiftKey ? 1200 : 250;
    onChange(clamp(drag.current.start + (drag.current.y - e.clientY) / pixelsForFullRange));
  };

  const onPointerUp = () => {
    if (!drag.current) return;
    drag.current = null;
    onGestureEnd?.();
  };

  const onWheel = (e) => {
    if (disabled) return;
    const step = (wheelStep ?? (e.shiftKey ? 0.002 : 0.01)) * Math.sign(-e.deltaY);
    onGestureStart?.();
    onChange(clamp(normalised + step));
    onGestureEnd?.();
  };

  const commitTyped = (text) => {
    setEditing(false);
    const value = parseValue(text);
    if (value !== null && !Number.isNaN(value)) onTypeValue?.(value);
  };

  // LEDs 0..lastLit are on; the next one catches a little spill from its neighbour.
  const lastLit = Math.floor(normalised * (ledCount - 1) + 1e-6);
  const leds = Array.from({ length: ledCount }, (_, i) => {
    const t = i / (ledCount - 1);
    const a = ((-SWEEP / 2 + t * SWEEP - 90) * Math.PI) / 180;
    return (
      <circle
        key={i}
        cx={100 + Math.cos(a) * 92}
        cy={100 + Math.sin(a) * 92}
        r={size >= 120 ? 3.2 : 4.2}
        className={i <= lastLit ? 'led led-on' : i === lastLit + 1 ? 'led led-bleed' : 'led'}
      />
    );
  });

  const knurl = Array.from({ length: 48 }, (_, i) => (
    <line key={i} x1="100" y1="27" x2="100" y2="35" transform={`rotate(${(i * 360) / 48} 100 100)`} />
  ));

  return (
    <div className={`knob ${disabled ? 'knob-disabled' : ''}`} style={{ width: Math.max(size, 96) }}>
      <div className="silkscreen knob-label">{label}</div>

      <svg
        className="knob-svg"
        viewBox="0 0 200 200"
        width={size}
        height={size}
        onPointerDown={onPointerDown}
        onPointerMove={onPointerMove}
        onPointerUp={onPointerUp}
        onPointerCancel={onPointerUp}
        onWheel={onWheel}
        onDoubleClick={() => !disabled && onReset?.()}
        role="slider"
        aria-label={label}
        aria-valuenow={Number(normalised.toFixed(3))}
        aria-valuemin={0}
        aria-valuemax={1}
      >
        <defs>
          <radialGradient id={`skirt-${uid}`} cx="50%" cy="35%" r="70%">
            <stop offset="0%" stopColor="#3a3d44" />
            <stop offset="100%" stopColor="#101114" />
          </radialGradient>
          <radialGradient id={`cap-${uid}`} cx="40%" cy="30%" r="80%">
            <stop offset="0%" stopColor="#d9dce1" />
            <stop offset="45%" stopColor="#9a9ea6" />
            <stop offset="100%" stopColor="#4b4e55" />
          </radialGradient>
          <filter id={`shadow-${uid}`} x="-30%" y="-30%" width="160%" height="160%">
            <feDropShadow dx="0" dy="6" stdDeviation="6" floodColor="#000" floodOpacity="0.65" />
          </filter>
        </defs>

        <g className="leds">{leds}</g>

        {/* fixed: shadow + skirt body */}
        <circle cx="100" cy="100" r="74" fill={`url(#skirt-${uid})`} filter={`url(#shadow-${uid})`} />

        {/* rotating: knurling, cap, indicator */}
        <g transform={`rotate(${angle} 100 100)`}>
          <g className="knurl">{knurl}</g>
          <circle cx="100" cy="100" r="54" fill={`url(#cap-${uid})`} />
          <line className="indicator" x1="100" y1="52" x2="100" y2="76" />
        </g>

        {/* fixed: specular highlight so the light source never spins */}
        <ellipse cx="88" cy="74" rx="30" ry="16" className="highlight" />
      </svg>

      {editing ? (
        <input
          className="lcd lcd-input"
          autoFocus
          defaultValue={editValue}
          onBlur={(e) => commitTyped(e.target.value)}
          onKeyDown={(e) => {
            if (e.key === 'Enter') commitTyped(e.currentTarget.value);
            if (e.key === 'Escape') setEditing(false);
          }}
        />
      ) : (
        <button className="lcd" disabled={disabled} onClick={() => setEditing(true)} title="Click to type a value">
          <span className="lcd-value">{valueText}</span>
          <span className="lcd-unit">{unit}</span>
        </button>
      )}
    </div>
  );
}

/** Knob bound to an automatable plugin parameter (JUCE WebSliderRelay). */
export function ParamKnob({ paramId, label, mock, size, format, unit }) {
  const slider = useSliderParam(paramId, mock);
  const props = slider?.properties ?? mock.properties;
  const scaled = slider ? slider.getScaledValue() : mock.defaultValue;
  const normalised = slider ? slider.getNormalisedValue() : toNormalised(props, scaled);
  const text = format ? format(scaled) : scaled.toFixed(decimalsFor(props.interval));
  const unitText = typeof unit === 'function' ? unit(scaled) : (props.label || '');

  const set = (n) => slider?.setNormalisedValue(n);
  const gesture = (fn) => () => slider && fn.call(slider);
  const oneShot = (n) => { slider?.sliderDragStarted(); set(n); slider?.sliderDragEnded(); };

  return (
    <KnobControl
      label={label}
      size={size}
      normalised={normalised}
      valueText={text}
      unit={unitText}
      editValue={scaled.toFixed(decimalsFor(props.interval))}
      onGestureStart={gesture(function () { this.sliderDragStarted(); })}
      onChange={set}
      onGestureEnd={gesture(function () { this.sliderDragEnded(); })}
      onReset={() => oneShot(toNormalised(props, mock.defaultValue))}
      onTypeValue={(v) => oneShot(toNormalised(props, v))}
    />
  );
}

// Render-setting value <-> 0..1, honouring log scaling and step.
const specToNorm = (spec, v) =>
  spec.log && spec.min > 0
    ? Math.log(v / spec.min) / Math.log(spec.max / spec.min)
    : (v - spec.min) / (spec.max - spec.min);

const normToSpec = (spec, n) => {
  const raw = spec.log && spec.min > 0
    ? spec.min * Math.pow(spec.max / spec.min, n)
    : spec.min + n * (spec.max - spec.min);
  const snapped = spec.step ? Math.round(raw / spec.step) * spec.step : raw;
  return Math.min(spec.max, Math.max(spec.min, snapped));
};

/**
 * Knob for a render setting (algorithm or mode parameter described by a ParamSpec).
 * Turns locally while dragging and commits on release, because every change selects
 * a different render folder.
 */
export function SettingKnob({ spec, value, onCommit, size = 92, disabled }) {
  const [local, setLocal] = useState(null);
  const pending = useRef(null); // latest dragged value, readable synchronously on gesture end
  const shown = local ?? value;

  useEffect(() => setLocal(null), [value]);

  const commit = (v) => {
    pending.current = null;
    setLocal(v);
    if (Math.abs(v - value) > 1e-9) onCommit(spec.id, v);
  };

  const change = (n) => {
    pending.current = normToSpec(spec, n);
    setLocal(pending.current);
  };

  // Switch settings (spec.choices) click between named positions and show the name.
  const choices = spec.choices?.length ? spec.choices : null;
  const text = choices ? choices[Math.round(shown)] ?? '' : shown.toFixed(decimalsFor(spec.step));
  const parseChoice = (typed) => {
    const t = typed.trim().toLowerCase();
    const i = choices.findIndex((c) => c.toLowerCase().startsWith(t));
    return t && i >= 0 ? i : parseFloat(typed);
  };

  return (
    <KnobControl
      label={spec.name}
      size={size}
      disabled={disabled}
      normalised={Math.min(1, Math.max(0, specToNorm(spec, shown)))}
      valueText={text}
      unit={choices ? '' : spec.unit}
      editValue={text}
      parseValue={choices ? parseChoice : undefined}
      wheelStep={choices ? 1 / Math.max(1, choices.length - 1) : null}
      onChange={change}
      onGestureEnd={() => pending.current !== null && commit(pending.current)}
      onReset={() => commit(spec.default)}
      onTypeValue={(v) => commit(Math.min(spec.max, Math.max(spec.min, choices ? Math.round(v) : v)))}
    />
  );
}
