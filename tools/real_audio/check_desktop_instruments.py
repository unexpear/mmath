"""Test the desktop tuner against synthetic WAVs and a silent SDL dummy microphone."""

import argparse
from array import array
from concurrent.futures import ThreadPoolExecutor
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import wave


# Physical order, highest string number first. High-G ukulele is re-entrant.
STRINGS = {
    "guitar": ("Standard E", (40, 45, 50, 55, 59, 64)),
    "bass": ("4-string standard", (28, 33, 38, 43)),
    "ukulele": ("High G", (67, 60, 64, 69)),
    "violin": ("Standard G D A E", (55, 62, 69, 76)),
    "viola": ("Standard C G D A", (48, 55, 62, 69)),
    "cello": ("Standard C G D A", (36, 43, 50, 57)),
    "mandolin": ("Standard G D A E", (55, 62, 69, 76)),
    "mandola": ("Standard C G D A", (48, 55, 62, 69)),
    "double-bass": ("Standard E A D G", (28, 33, 38, 43)),
}

DEFAULT_SOUNDS = {
    "tuner": "Pure tone", "piano": "Grand piano", "guitar": "Steel guitar",
    "bass": "Electric bass", "ukulele": "Tenor ukulele", "violin": "Solo violin",
    "viola": "Viola section", "cello": "Cello section", "mandolin": "Mandolin",
    "mandola": "Mandola", "double-bass": "Double bass", "orchestra": "Full orchestra",
}


def cases(quick):
    for instrument, (_, notes) in STRINGS.items():
        for index, midi in enumerate(notes[:1] if quick else notes):
            yield instrument, len(notes) - index, midi, 0
        if not quick or instrument == "bass":
            yield instrument, 0, None, 0
    for midi in ((21, 108) if quick else (21, 48, 69, 108)):
        yield "piano", 0, midi, 0
    yield "tuner", 0, 69, 0
    yield "orchestra", 0, 60, 0
    yield "bass", 4, 28, -11
    yield "ukulele", 4, 67, 13
    if not quick:
        yield "cello", 2, 50, -15
        yield "mandolin", 1, 76, 9


def write_tone(path, hz):
    rate = 48000
    step = math.tau * hz / rate
    samples = array("h", (round(11200 * math.sin(step * i)) for i in range(5 * rate)))
    if sys.byteorder == "big":
        samples.byteswap()
    with wave.open(str(path), "wb") as wav:
        wav.setparams((1, 2, rate, 0, "NONE", ""))
        wav.writeframes(samples.tobytes())


def capture(exe, env, instrument, string, midi, cents):
    silence = midi is None
    target = 0.0 if silence else 440 * 2 ** ((midi - 69) / 12)
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        if not silence:
            write_tone(work / "note.wav", target * 2 ** (cents / 1200))
        # Capture uses wall time. Leave time for microphone startup or the
        # rolling tuner to acquire a low string on a busy runner.
        seconds = "1.6" if silence or midi < 48 else "1.05"
        args = [exe, "--capture", "view.png", "--seconds", seconds,
                "--mute", "--" + instrument, "--mic" if silence else "note.wav"]
        proc = subprocess.run(args, cwd=work, env=env, timeout=90, capture_output=True,
                              text=True, errors="replace")
        log = proc.stdout + proc.stderr
        if proc.returncode or "Sanitizer" in log or "runtime error:" in log:
            report = work / "view.png.txt"
            if report.is_file():
                log += "\n" + report.read_text(errors="replace")
            raise RuntimeError(f"exit {proc.returncode}\n{log}")
        with (work / "view.png").open("rb") as image:
            if image.read(8) != b"\x89PNG\r\n\x1a\n":
                raise RuntimeError("missing PNG signature")
        stats = dict(line.split("=", 1) for line in (work / "view.png.txt").read_text().splitlines()
                     if "=" in line)

    expected = {
        "saved": "1", "tunerView": "1", "audioDriver": "dummy", "outputMuted": "1", "audioError": "",
        "sourceMode": "2" if silence else "1", "tuneVoiced": "0" if silence else "1",
        "instrument": "General music" if instrument == "tuner" else instrument.replace("-", " ").capitalize(),
        "previewVoice": DEFAULT_SOUNDS[instrument],
        "tuning": STRINGS[instrument][0] if instrument in STRINGS else "Chromatic",
        "targetString": str(string),
    }
    for key, value in expected.items():
        if stats.get(key) != value:
            raise RuntimeError(f"expected {key}={value!r}, got {stats.get(key)!r}, "
                               f"position={stats.get('position')}, analysisFrames={stats.get('analysisFrames')}, "
                               f"tuneHz={stats.get('tuneHz')}, rmsDb={stats.get('rmsDb')}")
    if silence and int(stats["inputFrames"]) <= 0:
        raise RuntimeError("no input frames from the dummy microphone")
    if not math.isclose(float(stats["targetHz"]), target, abs_tol=0.01):
        raise RuntimeError(f"expected {target:.3f} Hz target, got {stats['targetHz']}")
    if not math.isclose(float(stats["targetCents"]), cents, abs_tol=2):
        raise RuntimeError(f"expected {cents:+d} cents, got {stats['targetCents']}")
    if not silence:
        measured = 1200 * math.log2(float(stats["tuneHz"]) / target)
        if not math.isclose(measured, cents, abs_tol=2):
            raise RuntimeError(f"detected {stats['tuneHz']} Hz, expected {cents:+d} cents from {target:.3f} Hz")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--quick", action="store_true", help="sample one open string per instrument")
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_VIDEO_DRIVER="dummy",
               SDL_RENDER_DRIVER="software", SDL_FRAMEBUFFER_ACCELERATION="0")

    def check(case):
        instrument, string, midi, cents = case
        label = "dummy mic" if midi is None else f"MIDI {midi}, {cents:+d} cents"
        if string:
            label += f", string {string}"
        try:
            capture(exe, env, *case)
        except (OSError, subprocess.TimeoutExpired, RuntimeError, KeyError, ValueError) as error:
            print(f"FAIL {instrument} {label} - {error}", flush=True)
            return False
        print(f"PASS {instrument} {label}", flush=True)
        return True

    with ThreadPoolExecutor(max_workers=2) as pool:
        results = list(pool.map(check, cases(args.quick)))
    print(f"{sum(results)} of {len(results)} passed")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
