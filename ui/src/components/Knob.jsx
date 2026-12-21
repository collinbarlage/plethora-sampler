import { memo, useCallback, useEffect, useId, useLayoutEffect, useMemo, useRef, useState } from 'react';
import { toNormalised, useSliderParam } from '../juce/params.js';

const SWEEP = 270; // degrees of rotation from min to max

// Knob dimensions in the 200x200 viewBox.
const CAP_R = 46;     // cap radius
const CAP_H = 21;     // cap height
const SKIRT_R = 64;   // flange radius
const SKIRT_H = 8;    // flange height
const RIDGE_COUNT = 88;

// One camera hangs over the centre of the panel. A knob off to one side is seen at an angle:
// its top face is thrown outwards and the side wall facing the centre shows, so a knob on the
// left shows its right side and a knob near the top shows its underside. CAMERA is how far a
// top face moves, per unit of knob height, for a knob half a panel-width from the centre.
const CAMERA = 0.75;
const LEAN_STEP = 0.02; // leans are rounded so the textured body re-renders only on real moves

// The light is fixed in the room: upper left, a little in front.
const LIGHT = (() => {
  const a = (-38 * Math.PI) / 180;
  return { x: Math.sin(a), y: -Math.cos(a) };
})();

const shade = (level) => {
  const v = Math.round(7 + Math.max(0, Math.min(1, level)) * 58);
  return `rgb(${v},${v},${v + 3})`;
};

/**
 * A vertical cylinder of radius r standing at `base`, whose top face is seen at `top`.
 * Returns its outline (base circle + connecting band), the shading across the visible wall,
 * and the visible ridge lines.
 */
function cylinder(base, top, r, ridges) {
  const vx = top.x - base.x;
  const vy = top.y - base.y;
  const len = Math.hypot(vx, vy);
  if (len < 0.05) return null;
  const w = { x: -vx / len, y: -vy / len }; // the direction the visible wall faces
  const n = { x: -w.y, y: w.x };            // across the wall
  const band = [
    [base.x + n.x * r, base.y + n.y * r], [top.x + n.x * r, top.y + n.y * r],
    [top.x - n.x * r, top.y - n.y * r], [base.x - n.x * r, base.y - n.y * r],
  ].map((p) => p.join(',')).join(' ');

  // Brightness across the wall: the surface normal at s (-1..1 across) is s*n + sqrt(1-s^2)*w.
  const stops = Array.from({ length: 9 }, (_, i) => {
    const s = 1 - (i / 8) * 2;
    const c = Math.sqrt(Math.max(0, 1 - s * s));
    const lit = Math.max(0, (s * n.x + c * w.x) * LIGHT.x + (s * n.y + c * w.y) * LIGHT.y);
    return { offset: i / 8, color: shade(0.12 + 0.55 * lit * (0.35 + 0.65 * c)) };
  });

  const lines = [];
  for (let i = 0; i < ridges; i++) {
    const phi = (i / ridges) * Math.PI * 2;
    const u = { x: Math.cos(phi), y: Math.sin(phi) };
    const facing = u.x * w.x + u.y * w.y; // 1 = faces the camera, 0 = edge-on
    if (facing < 0.04) continue;
    const lit = 0.5 + 0.5 * (u.x * LIGHT.x + u.y * LIGHT.y);
    const width = 0.4 + 1.5 * facing;
    const off = { x: -u.y * width * 0.6, y: u.x * width * 0.6 }; // highlight beside the groove
    lines.push({
      x1: base.x + u.x * r, y1: base.y + u.y * r, x2: top.x + u.x * r, y2: top.y + u.y * r,
      off, width, lit,
    });
  }
  return {
    band, lines, stops,
    from: { x: base.x + n.x * r, y: base.y + n.y * r },
    to: { x: base.x - n.x * r, y: base.y - n.y * r },
  };
}

/** Where every part of the knob lands for a given lean (top-face shift per unit height). */
function knobGeometry(lean) {
  const skirtShift = { x: lean.x * SKIRT_H, y: lean.y * SKIRT_H };
  const capShift = { x: lean.x * CAP_H, y: lean.y * CAP_H };
  // The base sits on the shaft, concentric with the LED ring printed on the panel; only the
  // parts above the panel are thrown off-centre by the camera angle.
  const base = { x: 100, y: 100 };
  const skirtTop = { x: base.x + skirtShift.x, y: base.y + skirtShift.y };
  const capTop = { x: skirtTop.x + capShift.x, y: skirtTop.y + capShift.y };
  return {
    base, skirtTop, capTop,
    skirtWall: cylinder(base, skirtTop, SKIRT_R, 0),
    capWall: cylinder(skirtTop, capTop, CAP_R, RIDGE_COUNT),
  };
}

function Wall({ wall, base, r, gradId }) {
  if (!wall) return null;
  return (
    <>
      <linearGradient id={gradId} gradientUnits="userSpaceOnUse"
        x1={wall.from.x} y1={wall.from.y} x2={wall.to.x} y2={wall.to.y}>
        {wall.stops.map((s) => <stop key={s.offset} offset={s.offset} stopColor={s.color} />)}
      </linearGradient>
      <circle cx={base.x} cy={base.y} r={r} fill={`url(#${gradId})`} />
      <polygon points={wall.band} fill={`url(#${gradId})`} />
      {wall.lines.length > 0 && (
        <g strokeLinecap="butt">
          {wall.lines.map((l, i) => (
            <g key={i}>
              <line x1={l.x1} y1={l.y1} x2={l.x2} y2={l.y2} stroke="#000" strokeOpacity="0.75" strokeWidth={l.width} />
              <line x1={l.x1 + l.off.x} y1={l.y1 + l.off.y} x2={l.x2 + l.off.x} y2={l.y2 + l.off.y}
                stroke="#fff" strokeOpacity={0.03 + 0.2 * l.lit} strokeWidth={l.width * 0.45} />
            </g>
          ))}
        </g>
      )}
    </>
  );
}

/**
 * The static, textured part of the knob: matte black bakelite with a grainy top, a knurled
 * crown and a flared flange. Memoised so it is rendered (and its noise filter rasterised)
 * once, and again only if the knob moves on the panel, however much it is turned.
 */
const KnobBody = memo(function KnobBody({ uid, geo }) {
  const id = (name) => `${name}-${uid}`;
  const url = (name) => `url(#${id(name)})`;
  const { base, skirtTop: S, capTop: C } = geo;
  return (
    <svg className="knob-layer" viewBox="0 0 200 200" aria-hidden="true">
      <defs>
        {/* Matte plastic grain: noise used as a bump map, lit, then laid over the base colour. */}
        <filter id={id('grain')} x="0" y="0" width="100%" height="100%" colorInterpolationFilters="sRGB">
          <feTurbulence type="fractalNoise" baseFrequency="0.62" numOctaves="2" seed="3" result="noise" />
          <feDiffuseLighting in="noise" surfaceScale="2.2" diffuseConstant="1" lightingColor="#ffffff" result="bump">
            <feDistantLight azimuth="225" elevation="48" />
          </feDiffuseLighting>
          {/* bright bumps -> faint white specks; dark pits -> black specks */}
          <feColorMatrix in="bump" type="matrix" result="hi"
            values="0 0 0 0 1  0 0 0 0 1  0 0 0 0 1  0.7 0 0 0 -0.52" />
          <feColorMatrix in="bump" type="matrix" result="lo"
            values="0 0 0 0 0  0 0 0 0 0  0 0 0 0 0  -1.1 0 0 0 0.62" />
          <feMerge result="grain">
            <feMergeNode in="SourceGraphic" />
            <feMergeNode in="lo" />
            <feMergeNode in="hi" />
          </feMerge>
          <feComposite in="grain" in2="SourceAlpha" operator="in" />
        </filter>
        <filter id={id('shadow')} x="-40%" y="-40%" width="180%" height="180%">
          <feGaussianBlur stdDeviation="7" />
        </filter>

        <linearGradient id={id('flange')} x1="0.15" y1="0.05" x2="0.85" y2="0.95">
          <stop offset="0" stopColor="#3c3c3f" />
          <stop offset="0.45" stopColor="#1e1e20" />
          <stop offset="1" stopColor="#0b0b0c" />
        </linearGradient>
        <radialGradient id={id('face')} cx="0.36" cy="0.3" r="0.85">
          <stop offset="0" stopColor="#3a3a3d" />
          <stop offset="0.55" stopColor="#232325" />
          <stop offset="1" stopColor="#141415" />
        </radialGradient>
        <linearGradient id={id('rim')} x1="0.2" y1="0" x2="0.8" y2="1">
          <stop offset="0" stopColor="#ffffff" stopOpacity="0.38" />
          <stop offset="0.45" stopColor="#ffffff" stopOpacity="0.04" />
          <stop offset="1" stopColor="#000000" stopOpacity="0.5" />
        </linearGradient>
      </defs>

      {/* contact shadow on the panel, thrown down and to the right by the fixed light */}
      <ellipse cx={base.x + 6} cy={base.y + 11} rx={SKIRT_R + 2} ry={SKIRT_R - 4} fill="#000" opacity="0.7" filter={url('shadow')} />

      {/* flange: side wall, then its grainy top with a ring of fine teeth around the edge */}
      <Wall wall={geo.skirtWall} base={base} r={SKIRT_R} gradId={id('skirtwall')} />
      <circle cx={S.x} cy={S.y} r={SKIRT_R} fill={url('flange')} filter={url('grain')} />
      <circle cx={S.x} cy={S.y} r={SKIRT_R - 4.5} fill="none" stroke="#000" strokeOpacity="0.5"
        strokeWidth="7" strokeDasharray="2.1 2.6" />
      <circle cx={S.x} cy={S.y} r={SKIRT_R - 0.6} fill="none" stroke={url('rim')} strokeWidth="1.2" />

      {/* cap: knurled side wall standing on the flange */}
      <ellipse cx={S.x + 3} cy={S.y + 4} rx={CAP_R + 4} ry={CAP_R + 1} fill="#000" opacity="0.55" filter={url('shadow')} />
      <Wall wall={geo.capWall} base={S} r={CAP_R} gradId={id('capwall')} />

      {/* cap top: knurled crown around a flat, grainy face */}
      <circle cx={C.x} cy={C.y} r={CAP_R} fill={url('face')} filter={url('grain')} />
      <circle cx={C.x} cy={C.y} r={CAP_R - 3} fill="none" stroke="#000" strokeOpacity="0.55"
        strokeWidth="6" strokeDasharray="1.7 1.9" />
      <circle cx={C.x} cy={C.y} r={CAP_R - 6.5} fill="none" stroke="#000" strokeOpacity="0.45" strokeWidth="1.2" />
      <circle cx={C.x} cy={C.y} r={CAP_R - 7.6} fill="none" stroke="#fff" strokeOpacity="0.06" strokeWidth="0.8" />
      <circle cx={C.x} cy={C.y} r={CAP_R - 0.5} fill="none" stroke={url('rim')} strokeWidth="1.3" />

      {/* broad, soft sheen: the material is matte, so no hard specular spot */}
      <ellipse cx={C.x - 16} cy={C.y - 20} rx="26" ry="15" fill="#fff" opacity="0.05" filter={url('shadow')} />
    </svg>
  );
});

/**
 * How far this knob leans, from where it sits relative to the centre of the panel.
 * Re-measured after every render (cheap: only reads layout) and when fonts or the window change.
 */
function useCameraLean(ref) {
  const [lean, setLean] = useState({ x: 0, y: 0 });
  const measure = useCallback(() => {
    const el = ref.current;
    const panel = el?.closest('.panel');
    if (!el || !panel) return;
    const k = el.getBoundingClientRect();
    const p = panel.getBoundingClientRect();
    if (!p.width) return;
    const half = p.width / 2; // same scale on both axes: one round camera lens
    const q = (v) => Math.round(v / LEAN_STEP) * LEAN_STEP;
    const x = q((((k.left + k.width / 2) - (p.left + half)) / half) * CAMERA);
    const y = q((((k.top + k.height / 2) - (p.top + p.height / 2)) / half) * CAMERA);
    setLean((old) => (old.x === x && old.y === y ? old : { x, y }));
  }, [ref]);
  useLayoutEffect(measure);
  useEffect(() => {
    document.fonts?.ready.then(measure);
    window.addEventListener('resize', measure);
    // A knob can be moved by its surroundings without re-rendering (a section growing, a
    // neighbour appearing), so re-measure whenever its section or its row changes size.
    const el = ref.current;
    const watched = [el?.closest('.section'), el?.closest('.knob')?.parentElement].filter(Boolean);
    const observer = typeof ResizeObserver !== 'undefined' ? new ResizeObserver(() => measure()) : null;
    watched.forEach((node) => observer?.observe(node));
    return () => {
      window.removeEventListener('resize', measure);
      observer?.disconnect();
    };
  }, [measure, ref]);
  return lean;
}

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
  const dialRef = useRef(null);
  const lean = useCameraLean(dialRef);
  const geo = useMemo(() => knobGeometry(lean), [lean]);
  const C = geo.capTop;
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

  return (
    <div className={`knob ${disabled ? 'knob-disabled' : ''}`} style={{ width: Math.max(size, 96) }}>
      <div className="silkscreen knob-label">{label}</div>

      <div
        ref={dialRef}
        className="knob-dial"
        style={{ width: size, height: size }}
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
        <svg className="knob-layer" viewBox="0 0 200 200"><g className="leds">{leds}</g></svg>
        <KnobBody uid={uid} geo={geo} />
        {/* Only the pointer turns, on its own compositor layer: the textured body is never repainted. */}
        <svg
          className="knob-layer knob-pointer"
          viewBox="0 0 200 200"
          style={{ transform: `rotate(${angle}deg)`, transformOrigin: `${C.x / 2}% ${C.y / 2}%` }}
        >
          <line className="pointer-groove" x1={C.x} y1={C.y - 12} x2={C.x} y2={C.y - 39.5} />
          <line className="pointer" x1={C.x} y1={C.y - 13} x2={C.x} y2={C.y - 38.5} />
        </svg>
      </div>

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
