"""Render a sample through several time-stretch algorithms for A/B listening.

Usage (from the repo root, with the venv active):

    python prototype/stretch_compare.py --make-test-signals
    python prototype/stretch_compare.py prototype/reference/test_clicks.wav --stretch 2 4 8
    python prototype/stretch_compare.py my_loop.wav --stretch 4 8 --wsola-frame 512 1024 2048

Output goes to prototype/renders/<input name>/<algorithm>_x<stretch>.wav.
Compare the renders with your XDJ recordings (put them in prototype/reference/).
"""

import argparse
import shutil
from pathlib import Path

import numpy as np
import soundfile as sf

HERE = Path(__file__).resolve().parent
RENDERS = HERE / "renders"
REFERENCE = HERE / "reference"


def make_test_signals(sr: int = 44100) -> None:
    """Writes signals that expose how an algorithm behaves."""
    REFERENCE.mkdir(exist_ok=True)
    seconds = 4
    t = np.arange(sr * seconds) / sr

    # Click train: each click gets repeated at the grain spacing when stretched,
    # so window size and hop can be read straight off the waveform.
    clicks = np.zeros_like(t)
    clicks[:: sr // 4] = 0.9
    sf.write(REFERENCE / "test_clicks.wav", clicks, sr)

    # Sustained chord: shows phasiness, ripple and pitch discontinuities.
    chord = sum(np.sin(2 * np.pi * f * t) for f in (220.0, 277.18, 329.63)) / 4
    sf.write(REFERENCE / "test_chord.wav", chord.astype(np.float32), sr)

    # Sweep: shows how artifacts change with frequency.
    sweep = 0.5 * np.sin(2 * np.pi * (100 * t + (4000 - 100) * t**2 / (2 * seconds)))
    sf.write(REFERENCE / "test_sweep.wav", sweep.astype(np.float32), sr)

    print(f"Test signals written to {REFERENCE}")


def render_audiotsm(name, make_tsm, src: Path, dst: Path) -> None:
    from audiotsm.io.wav import WavReader, WavWriter

    with WavReader(str(src)) as reader:
        with WavWriter(str(dst), reader.channels, reader.samplerate) as writer:
            make_tsm(reader.channels).run(reader, writer)
    print(f"  {name:<28} -> {dst.name}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("input", nargs="?", type=Path, help="WAV file to stretch")
    parser.add_argument("--stretch", type=float, nargs="+", default=[2.0, 4.0, 8.0],
                        help="stretch factors (2 = twice as long)")
    parser.add_argument("--wsola-frame", type=int, nargs="+", default=[1024],
                        help="WSOLA frame lengths in samples to try")
    parser.add_argument("--make-test-signals", action="store_true")
    args = parser.parse_args()

    if args.make_test_signals:
        make_test_signals()
        if args.input is None:
            return

    if args.input is None:
        parser.error("give an input WAV file (or --make-test-signals)")

    from audiotsm import ola, wsola, phasevocoder
    from audiotsm.base.tsm import PhaseLocking  # noqa: F401  (kept for experimenting)

    out_dir = RENDERS / args.input.stem
    out_dir.mkdir(parents=True, exist_ok=True)
    shutil.copy(args.input, out_dir / f"original{args.input.suffix}")

    for stretch in args.stretch:
        speed = 1.0 / stretch
        print(f"x{stretch:g}")

        render_audiotsm("OLA", lambda ch: ola(ch, speed=speed),
                        args.input, out_dir / f"ola_x{stretch:g}.wav")

        for frame in args.wsola_frame:
            render_audiotsm(f"WSOLA frame={frame}", lambda ch, f=frame: wsola(ch, speed=speed, frame_length=f),
                            args.input, out_dir / f"wsola_f{frame}_x{stretch:g}.wav")

        render_audiotsm("Phase vocoder", lambda ch: phasevocoder(ch, speed=speed),
                        args.input, out_dir / f"pv_x{stretch:g}.wav")

        # Rubber Band, if the command-line tool is installed
        if shutil.which("rubberband"):
            import pyrubberband as pyrb
            y, sr = sf.read(args.input)
            sf.write(out_dir / f"rubberband_x{stretch:g}.wav", pyrb.time_stretch(y, sr, speed), sr)
            print(f"  {'Rubber Band':<28} -> rubberband_x{stretch:g}.wav")

    print(f"\nRenders in {out_dir}")


if __name__ == "__main__":
    main()
