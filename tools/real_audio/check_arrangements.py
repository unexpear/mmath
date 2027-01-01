"""Render the editable orchestral scores and exercise the arranger's limits with dummy SDL devices."""

import argparse
import filecmp
import math
import os
from pathlib import Path
import subprocess
import tempfile
import wave


def bar_ends(source, bpm, bars):
    """Compute absolute 48 kHz frame boundaries from the score's eighth-note marks."""
    tempo = {}
    if isinstance(source, Path):
        lines = source.read_text(encoding="utf-8").splitlines()
        if lines[0].startswith(("MMathEn-6 ", "MMathEn-7 ", "MMathEn-8 ")):
            for line in lines[2:2 + int(lines[1])]:
                tick, value = map(int, line.split())
                tempo[tick] = value
    lengths = [48000 * 30 / tempo.get(tick, bpm) for tick in range(bars * 8)]
    return [int(math.fsum(lengths[:8 * bar]) + 0.5) for bar in range(1, bars + 1)]


def audible_stereo(pcm):
    """Require a signal above the bottom eight bits on each 24-bit channel."""
    # A single byte can vanish on a loud sample, or be 0xff on a -1 LSB sample.
    for channel in (0, 3):
        upper = zip(pcm[channel + 1::6], pcm[channel + 2::6])
        if not any(pair not in ((0, 0), (255, 255)) for pair in upper):
            return False
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    exe = parser.parse_args().exe.resolve(strict=True)
    scores = Path(__file__).resolve().parents[2] / "examples" / "arrangements"
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_VIDEO_DRIVER="dummy",
               SDL_RENDER_DRIVER="software", SDL_FRAMEBUFFER_ACCELERATION="0")
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)

        def render(source, name, bpm, tracks, bars):
            path = work / (name + ".wav")
            subprocess.run([exe, source, "--capture", "editor.png", "--seconds", "0.3",
                            "--export", path], check=True, cwd=work, env=env, timeout=180)
            stats = dict(line.split("=", 1) for line in (work / "editor.png.txt").read_text().splitlines()
                         if "=" in line)
            if stats.get("arrangeView") != "1" or stats.get("saved") != "1" or any(
                    int(stats[k]) != expected for k, expected in (("tracks", tracks), ("bars", bars), ("bpm", bpm))):
                raise RuntimeError(f"{name} opened with unexpected score settings")
            with wave.open(str(path), "rb") as audio:
                if (audio.getframerate(), audio.getnchannels(), audio.getsampwidth()) != (48000, 2, 3):
                    raise RuntimeError(f"{name} is not 48 kHz 24-bit stereo")
                ends = bar_ends(source, bpm, bars)
                if audio.getnframes() != ends[-1]:
                    raise RuntimeError(f"{name} has incorrect length")
                for bar, end in enumerate(ends, 1):
                    pcm = audio.readframes(end - audio.tell())
                    if audio.tell() != end or not audible_stereo(pcm):
                        raise RuntimeError(f"{name} has a short or silent channel in bar {bar}")
                print(f"PASS {name}, {tracks} tracks, {bars} bars, {audio.tell()} stereo frames", flush=True)
            return path

        render(scores / "First-Light.mmusic", "legacy", 104, 4, 4)
        copper = scores / "Copper-and-Cedar.mmusic"
        original = render(copper, "two-engines", 112, 6, 8)
        # Keep the custom cello, drum kit and A-50 mandolin alongside Auto.
        automatic = work / "Automatic.mmusic"
        automatic.write_text(copper.read_text(encoding="utf-8")
                             .replace('"Model alto sax"', '"Auto Solo violin"')
                             .replace('"Grand piano"', '"Auto Grand piano"')
                             .replace('"Electric bass"', '"Auto Pizzicato bass"'), encoding="utf-8")
        combined = render(automatic, "automatic", 112, 6, 8)
        if filecmp.cmp(original, combined, shallow=False):
            raise RuntimeError("Changing three instruments to Auto had no effect")
        if not filecmp.cmp(combined, render(automatic, "automatic-repeat", 112, 6, 8), shallow=False):
            raise RuntimeError("Replaying Auto with the same score changed the audio")
        built_in = render("--symphony", "orchestra", 104, 20, 24)
        editable = render(scores / "Northwind.mmusic", "Northwind", 104, 20, 24)
        if not filecmp.cmp(built_in, editable, shallow=False):
            raise RuntimeError("The editable Northwind score and the built-in orchestra differ")
        render(scores / "River-Suite.mmusic", "River-Suite", 84, 24, 64)
        render(scores / "Six-Lanterns.mmusic", "Six-Lanterns", 132, 6, 20)
        render(scores / "Harbor-Lights.mmusic", "Harbor-Lights", 120, 32, 80)
        render(scores / "First-Frost.mmusic", "First-Frost", 96, 8, 20)
        render(scores / "Glass-Garden.mmusic", "Glass-Garden", 100, 12, 24)
        render(scores / "Willow-Dance.mmusic", "Willow-Dance", 108, 14, 32)
        render(scores / "Ember-River.mmusic", "Ember-River", 96, 16, 32)

        # One event on the final eighth of every bar, all on the last track.
        full = work / "long.mmusic"
        full.write_text("MMathEn-4 48 128 -1 48 0 0\n" + '"Grand piano" 80 0 0 0 0\n' * 47 +
                        '"Pure tone" 80 0 0 128 0\n' +
                        "".join(f"{b*8+7} 69 -1 0 80 0\n" for b in range(128)))
        longest = render(full, "longest", 48, 48, 128)
        with wave.open(str(longest), "rb") as wav:
            wav.setpos(wav.getnframes() - 24000)
            if not audible_stereo(wav.readframes(24000)):
                raise RuntimeError("The last offbeat on track 48 was cut off")

        damaged = work / "damaged.mmusic"
        damaged.write_text(full.read_text().replace("1023 69", "1015 69"))
        proc = subprocess.run([exe, damaged, "--capture", "bad.png", "--seconds", "0.3",
                               "--export", editable], cwd=work, env=env, timeout=90)
        if proc.returncode != 4 or not filecmp.cmp(built_in, editable, shallow=False):
            raise RuntimeError("A duplicate tick must fail without replacing the previous export")
        print("PASS malformed score preserves previous export")


if __name__ == "__main__":
    main()
