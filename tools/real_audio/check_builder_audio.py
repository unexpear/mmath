"""Check Player Builder through SDL's disk playback device without using speakers."""

import argparse
import array
import hashlib
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile


PLAYERS = (
    "violin", "viola", "cello", "bass_arco", "guitar", "bass_pizz", "harp",
    "harpsichord", "electric_guitar", "piano", "glockenspiel", "celesta",
    "tubular_bells", "handbells", "snare", "drum_kit", "sleigh_bells",
    "flute", "clarinet", "alto_sax", "trumpet", "trombone",
)


def preview(exe, key, muted=False):
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        raw = folder / "preview.raw"
        env = dict(os.environ, SDL_AUDIO_DRIVER="disk", SDL_AUDIO_DISK_OUTPUT_FILE=str(raw),
                   SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_FRAMEBUFFER_ACCELERATION="0")
        command = [exe, "--builder", key, "--builder-play", "--players", "players.txt",
                   "--capture", "player.png", "--seconds", "1.25"]
        if muted:
            command.append("--mute")
        result = subprocess.run(command, cwd=tmp, env=env, capture_output=True, text=True, timeout=150)
        if result.returncode:
            raise RuntimeError(f"{key} exited with {result.returncode}\n{result.stderr}")
        report = (folder / "player.png.txt").read_text(encoding="utf-8").splitlines()
        stats = dict(line.split("=", 1) for line in report if "=" in line)
        expected = dict(builderView="1", audioDriver="disk", audioError="", outputRate="48000",
                        outputFormat=str(0x8120), outputChannels="2", outputMuted=str(int(muted)))
        if int(stats["builderFrames"]) <= 0 or any(stats[k] != v for k, v in expected.items()):
            raise RuntimeError(f"{key} unexpected playback state {stats}")
        audio = array.array("f", raw.read_bytes())
        if sys.byteorder != "little":
            audio.byteswap()
        if not audio or len(audio) % 2 or not all(math.isfinite(x) and abs(x) <= 1 for x in audio):
            raise RuntimeError(f"{key} invalid stereo signal")
        peak = max(map(abs, audio))
        if muted:
            if peak != 0:
                raise RuntimeError(f"{key} muted output reached {peak}")
            print(f"PASS {key} muted")
            return
        # Startup silence and total capture length depend on render time.
        # Compare an equal number of samples beginning at the first audible frame.
        start = next((i // 2 * 2 for i, x in enumerate(audio) if abs(x) > 1e-5), len(audio))
        attack = audio[start:start + 24000]
        if len(attack) < 24000 or sum(x*x for x in attack) < 1e-5:
            raise RuntimeError(f"{key} missing or silent attack")
        print(f"PASS {key} peak {peak:.4f}", flush=True)
        return hashlib.sha256(attack.tobytes()).digest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True, help="Path to the desktop executable")
    exe = parser.parse_args().exe.resolve(strict=True)
    heard = {}
    for key in PLAYERS:
        attack = preview(exe, key)
        if attack in heard:
            raise RuntimeError(f"{key} and {heard[attack]} have identical attacks")
        heard[attack] = key
    preview(exe, "drum_kit", muted=True)
    print(f"All {len(heard)} Player Builder previews and mute passed")


if __name__ == "__main__":
    main()
