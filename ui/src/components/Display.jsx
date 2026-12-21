import { useEffect, useRef } from 'react';

const W = 600;
const H = 168;
const SEGMENTS = 48; // vertical LED bars in the render progress meter

const STATUS_TEXT = {
  empty: 'NO SAMPLE',
  needsRender: 'NOT RENDERED',
  rendering: 'RENDERING',
  ready: 'READY',
};

/**
 * OLED-style main screen: the loaded sample's waveform, render status and progress.
 */
export default function Display({ state }) {
  const canvasRef = useRef(null);
  const peaks = state?.sample?.peaks;

  useEffect(() => {
    const ctx = canvasRef.current.getContext('2d');
    ctx.clearRect(0, 0, W, H);
    ctx.fillStyle = '#05090a';
    ctx.fillRect(0, 0, W, H);

    ctx.strokeStyle = 'rgba(80, 220, 200, 0.07)';
    ctx.lineWidth = 1;
    for (let x = 0; x < W; x += 40) {
      ctx.beginPath(); ctx.moveTo(x + 0.5, 0); ctx.lineTo(x + 0.5, H); ctx.stroke();
    }
    const mid = H / 2 + 8;
    ctx.beginPath(); ctx.moveTo(0, mid + 0.5); ctx.lineTo(W, mid + 0.5); ctx.stroke();

    if (!peaks?.length) return;

    // Mirrored peak waveform
    const max = Math.max(0.05, ...peaks);
    ctx.fillStyle = 'rgba(90, 235, 215, 0.85)';
    ctx.shadowColor = 'rgba(90, 235, 215, 0.6)';
    ctx.shadowBlur = 6;
    const barW = W / peaks.length;
    peaks.forEach((p, i) => {
      const h = Math.max(1, (p / max) * (H * 0.36));
      ctx.fillRect(i * barW, mid - h, Math.max(1, barW), h * 2);
    });
    ctx.shadowBlur = 0;
  }, [peaks]);

  const status = state?.status ?? 'empty';
  const sample = state?.sample;
  const progress = state?.progress ?? 0;
  const litSegments = Math.floor(progress * SEGMENTS + 1e-6);

  return (
    <div className="display-bezel">
      <div className="display" style={{ width: W, height: H }}>
        <canvas ref={canvasRef} width={W} height={H} />

        <div className="display-overlay">
          <span className="display-name">
            {sample ? `${sample.name}  ·  ${sample.durationSec.toFixed(2)} s  ·  ${sample.channels === 1 ? 'MONO' : 'STEREO'}` : 'PLETHORA'}
          </span>
          <span className={`display-status status-${status}`}>
            {STATUS_TEXT[status]}
            {status !== 'empty' && ` ${state.readyCount}/${state.totalNotes}`}
          </span>
        </div>

        {!sample && <div className="display-center">LOAD A SAMPLE TO BEGIN</div>}

        {status === 'needsRender' && <div className="display-center dim">PRESS RENDER TO BUILD THE INSTRUMENT</div>}

        {status === 'rendering' && (
          <div className="display-progress">
            <div className="progress-segments">
              {Array.from({ length: SEGMENTS }, (_, i) => (
                <span key={i} className={`seg ${i < litSegments ? 'seg-on' : i === litSegments ? 'seg-bleed' : ''}`} />
              ))}
            </div>
            <span className="progress-pct">{(progress * 100).toFixed(0)}%</span>
          </div>
        )}

        {state?.error && <div className="display-error">{state.error}</div>}
      </div>
    </div>
  );
}
