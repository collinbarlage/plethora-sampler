import { memo, useId } from 'react';
import { useToggleParam } from '../juce/params.js';

// Switch dimensions in the 120x64 viewBox.
const MID = { x: 60, y: 32 };
const HOLE = { x: 22, y: 14, w: 76, h: 36 };  // pill-shaped hole in the panel
const R = 12.5;       // lever radius
const TOP = 18;       // lever end, from the middle of the hole
const LEN = 7;        // how much of the lever's side shows: it barely leans

/**
 * A short chrome lever in a black pill-shaped hole, seen almost end-on and lit from the
 * upper left like the knobs. `side` is -1 (left) or 1 (right); the lever snaps between them,
 * as a real one does. Memoised: it redraws only when it is flipped.
 */
const SwitchArt = memo(function SwitchArt({ uid, side }) {
  const id = (name) => `${name}-${uid}`;
  const url = (name) => `url(#${id(name)})`;
  const top = { x: MID.x + side * TOP, y: MID.y };          // end face
  const base = { x: top.x - side * LEN, y: MID.y };         // where the side goes into the hole
  const wall = [
    [base.x, base.y - R], [top.x, top.y - R], [top.x, top.y + R], [base.x, base.y + R],
  ].map((p) => p.join(',')).join(' ');
  const rx = HOLE.h / 2;

  return (
    <svg className="toggle-art" viewBox="0 0 120 64" aria-hidden="true">
      <defs>
        <filter id={id('soft')} x="-50%" y="-50%" width="200%" height="200%">
          <feGaussianBlur stdDeviation="2.4" />
        </filter>
        <filter id={id('glow')} x="-50%" y="-50%" width="200%" height="200%">
          <feGaussianBlur stdDeviation="1.2" />
        </filter>
        <clipPath id={id('hole')}>
          <rect x={HOLE.x} y={HOLE.y} width={HOLE.w} height={HOLE.h} rx={rx} />
        </clipPath>
        {/* the hole: darkest under its top edge, its lower lip catching a little light */}
        <linearGradient id={id('depth')} x1="0" y1="0" x2="0" y2="1">
          <stop offset="0" stopColor="#000" stopOpacity="1" />
          <stop offset="0.55" stopColor="#000" stopOpacity="0" />
        </linearGradient>
        <linearGradient id={id('lip')} x1="0" y1="0" x2="0" y2="1">
          <stop offset="0" stopColor="#000" stopOpacity="0.8" />
          <stop offset="0.6" stopColor="#fff" stopOpacity="0.02" />
          <stop offset="1" stopColor="#fff" stopOpacity="0.22" />
        </linearGradient>
        {/* the lever's side: a chrome cylinder lying across the light */}
        <linearGradient id={id('side')} gradientUnits="userSpaceOnUse"
          x1="0" y1={MID.y - R} x2="0" y2={MID.y + R}>
          <stop offset="0" stopColor="#3a3d42" />
          <stop offset="0.14" stopColor="#c6c9ce" />
          <stop offset="0.3" stopColor="#f4f5f6" />
          <stop offset="0.52" stopColor="#8f939a" />
          <stop offset="0.78" stopColor="#3a3d43" />
          <stop offset="1" stopColor="#1b1d20" />
        </linearGradient>
        <linearGradient id={id('sink')} gradientUnits="userSpaceOnUse"
          x1={base.x - side * R} y1="0" x2={top.x} y2="0">
          <stop offset="0" stopColor="#000" stopOpacity="0.7" />
          <stop offset="1" stopColor="#000" stopOpacity="0" />
        </linearGradient>
        {/* the end face: flat, polished, with a soft sheen rather than a ball's hot spot */}
        <radialGradient id={id('face')} cx="0.42" cy="0.38" r="0.7">
          <stop offset="0" stopColor="#eceef0" />
          <stop offset="0.55" stopColor="#bfc2c7" />
          <stop offset="0.88" stopColor="#8b8f96" />
          <stop offset="1" stopColor="#6a6e75" />
        </radialGradient>
        <linearGradient id={id('edge')} x1="0.2" y1="0" x2="0.8" y2="1">
          <stop offset="0" stopColor="#ffffff" stopOpacity="0.85" />
          <stop offset="0.5" stopColor="#ffffff" stopOpacity="0.1" />
          <stop offset="1" stopColor="#000000" stopOpacity="0.6" />
        </linearGradient>
      </defs>

      {/* hole in the panel */}
      <rect x={HOLE.x} y={HOLE.y} width={HOLE.w} height={HOLE.h} rx={rx} fill="#050506" />
      <rect x={HOLE.x} y={HOLE.y} width={HOLE.w} height={HOLE.h} rx={rx} fill={url('depth')} />

      {/* lever's shadow on the floor of the hole, down and to the right */}
      <g clipPath={url('hole')}>
        <circle cx={top.x + 4} cy={top.y + 6} r={R} fill="#000" filter={url('soft')} />
      </g>

      {/* lever: a short side, then its end face */}
      <circle cx={base.x} cy={base.y} r={R} fill={url('side')} />
      <polygon points={wall} fill={url('side')} />
      <circle cx={base.x} cy={base.y} r={R} fill={url('sink')} />
      <polygon points={wall} fill={url('sink')} />
      <circle cx={top.x} cy={top.y} r={R} fill={url('face')} />
      <circle cx={top.x} cy={top.y} r={R - 0.5} fill="none" stroke={url('edge')} strokeWidth="1.4" />
      <ellipse cx={top.x - 3} cy={top.y - 3.6} rx="5" ry="3" fill="#fff" opacity="0.35"
        filter={url('glow')} transform={`rotate(-35 ${top.x - 3} ${top.y - 3.6})`} />

      {/* rim of the hole, over everything: dark top edge, lit lower lip */}
      <rect x={HOLE.x + 0.5} y={HOLE.y + 0.5} width={HOLE.w - 1} height={HOLE.h - 1} rx={rx - 0.5}
        fill="none" stroke={url('lip')} strokeWidth="1.2" />
    </svg>
  );
});

/**
 * Two-position lever switch bound to an on/off plugin parameter.
 * Off is the left position, on the right. Click the switch to flip it, or a label to pick it.
 */
export function ParamToggle({ paramId, offLabel, onLabel, mock }) {
  const toggle = useToggleParam(paramId, mock);
  const uid = useId().replace(/:/g, '');
  const on = toggle ? toggle.getValue() : mock.defaultValue;
  const set = (v) => toggle && v !== toggle.getValue() && toggle.setValue(v);

  return (
    <div className="toggle">
      <button className={`silkscreen toggle-label ${on ? '' : 'active'}`} onClick={() => set(false)}>
        {offLabel}
      </button>
      <button
        className="toggle-switch"
        role="switch"
        aria-checked={on}
        aria-label={`${offLabel} / ${onLabel}`}
        onClick={() => set(!on)}
        title={`${on ? onLabel : offLabel}: click to switch`}
      >
        <SwitchArt uid={uid} side={on ? 1 : -1} />
      </button>
      <button className={`silkscreen toggle-label ${on ? 'active' : ''}`} onClick={() => set(true)}>
        {onLabel}
      </button>
    </div>
  );
}
