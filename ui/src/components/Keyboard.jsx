import { useRef, useState } from 'react';
import { call } from '../juce/backend.js';

const BLACK = new Set([1, 3, 6, 8, 10]);
const WIDTH = 1020;

function describe(note, mode) {
  if (!note) return '';
  const value = mode === 'pitch'
    ? `${note.semitones > 0 ? '+' : ''}${note.semitones} st`
    : `×${note.stretch.toFixed(2)}`;
  return `${note.name}  ·  ${value}  ·  ${note.durationSec.toFixed(2)} s  ·  ${note.status.toUpperCase()}`;
}

/**
 * Key strip for the current note range (37..88 keys). Keys press in while playing; hover a key for its render status.
 * Click a key to audition it.
 */
export default function Keyboard({ notes, activeNotes, mode, rootNote }) {
  const [hover, setHover] = useState(null);
  const held = useRef(null);

  if (!notes?.length) return null;

  const whites = notes.filter((n) => !BLACK.has(n.note % 12));
  const whiteW = WIDTH / whites.length;
  const active = new Set(activeNotes);

  const press = (note) => { held.current = note; call('noteOn', note); };
  const release = () => {
    if (held.current !== null) call('noteOff', held.current);
    held.current = null;
  };

  let whiteIndex = 0;
  const keys = notes.map((n) => {
    const isBlack = BLACK.has(n.note % 12);
    // A range can start or end on a black key: keep those inside the strip.
    const width = isBlack ? whiteW * 0.6 : whiteW;
    const left = Math.min(WIDTH - width, Math.max(0, isBlack ? whiteIndex * whiteW - whiteW * 0.3 : whiteIndex * whiteW));
    if (!isBlack) whiteIndex++;

    return (
      <div
        key={n.note}
        className={[
          'key', isBlack ? 'key-black' : 'key-white', `key-${n.status}`,
          active.has(n.note) ? 'key-active' : '', n.note === rootNote && mode === 'pitch' ? 'key-root' : '',
        ].join(' ')}
        style={{ left, width }}
        onPointerDown={(e) => { e.currentTarget.setPointerCapture(e.pointerId); press(n.note); }}
        onPointerUp={release}
        onPointerCancel={release}
        onPointerEnter={() => setHover(n)}
        onPointerLeave={() => setHover((h) => (h === n ? null : h))}
      >
        {!isBlack && n.note % 12 === 0 && <span className="key-label">{n.name}</span>}
      </div>
    );
  });

  return (
    <div className="keyboard-wrap">
      <div className="keyboard" style={{ width: WIDTH }}>{keys}</div>
      <div className="keyboard-info lcd-text">
        {hover ? describe(hover, mode) : mode === 'pitch'
          ? 'PITCH: C3 = ORIGINAL · EACH KEY ONE SEMITONE · ALL SAME LENGTH'
          : 'STRETCH: SAME PITCH · LOW KEYS LONGEST · HIGH KEYS SHORTEST'}
      </div>
    </div>
  );
}
