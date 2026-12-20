"""Check desktop processing and capture failures without devices or test data."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile
import wave


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    exe = parser.parse_args().exe.resolve(strict=True)
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_VIDEO_DRIVER="dummy",
               SDL_RENDER_DRIVER="software", SDL_FRAMEBUFFER_ACCELERATION="0")
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)

        def capture(name, *options, expected=0):
            image = name + ".png"
            proc = subprocess.run([exe, "--capture", image, "--seconds", "0.4", *options],
                                  cwd=work, env=env, timeout=90)
            stats = dict(line.split("=", 1) for line in (work / (image + ".txt")).read_text().splitlines()
                         if "=" in line)
            print(name, proc.returncode, stats["status"], flush=True)
            if proc.returncode != expected or stats["saved"] != "1" or not (work / image).is_file():
                raise RuntimeError(f"{name} expected exit {expected} and a saved capture")
            return stats

        # Help and command-line errors must work even without an SDL display or device.
        offline = dict(env, SDL_AUDIO_DRIVER="unavailable", SDL_VIDEO_DRIVER="unavailable")
        for option in ("-h", "--help"):
            usage = subprocess.run([exe, option], check=True, capture_output=True, text=True,
                                   cwd=work, env=offline, timeout=15).stdout
            if not all(word in usage for word in ("F1", "--arrange", "--symphony", "--capture")):
                raise RuntimeError("Terminal help is missing desktop commands")
        for args in (["--unknown"], ["--tab", "wrong"], ["--export", "-h"], ["--shift", "+-2"],
                     ["--preset", "5z"], ["--method", "unknown"], ["--seek", "later"], ["--capture"],
                     ["--arrange", "--preset", "1"], ["--symphony", "--truepeak"], ["--arrange", "--comp"],
                     ["--mic", "input.wav"], ["--mic", "--export", "mix.wav"],
                     ["--arrange", "--export", "mix", "--capture", "./mix.wav"],
                     ["--match", "tone.wav", "--export", "tone"], ["--capture", "shot", "shot.txt"]):
            p = subprocess.run([exe, *args], capture_output=True, text=True, cwd=work, env=offline, timeout=15)
            if p.returncode != 1 or "--help" not in p.stderr:
                raise RuntimeError(f"Expected usage guidance for {args}")
        if list(work.iterdir()):
            raise RuntimeError("Checking command-line options created an unexpected file")
        print("Terminal help and invalid argument checks passed", flush=True)

        # No output should clobber an input, even through a relative path.
        score = work / "draft.mmusic"
        score.write_bytes(b"original draft")
        p = subprocess.run([exe, score, "--capture", "./draft.mmusic"], cwd=work, env=offline, timeout=15)
        if p.returncode != 1 or score.read_bytes() != b"original draft":
            raise RuntimeError("A screenshot replaced an input score")
        (work / "blocked.png.txt").mkdir()
        p = subprocess.run([exe, "--capture", "blocked.png"], cwd=work, env=offline, timeout=15,
                           capture_output=True, text=True)
        if p.returncode != 2 or "blocked.png.txt" not in p.stderr or (work / "blocked.png").exists():
            raise RuntimeError("Failed screenshot report was not detected")
        capture("folder", "blocked.png.txt", expected=3)
        capture("folder_match", "--match", "blocked.png.txt", expected=4)

        # Use the built-in four-second demo as a reference and input.
        capture("demo", "--flat", "--export", "reference.wav")
        for view in ("analyzer", "piano", "tuner"):
            options = [] if view == "analyzer" else ["--" + view]
            capture(view, "reference.wav", *options, "--preset", "1", "--export", view + ".wav")
        processed = (work / "analyzer.wav").read_bytes()
        if (processed == (work / "reference.wav").read_bytes() or
                any((work / name).read_bytes() != processed for name in ("tuner.wav", "piano.wav"))):
            raise RuntimeError("Monitoring mode changed or bypassed the exported processing")
        clip = work / "clip.WAV"
        clip.write_bytes(b"old contents")
        capture("clip", "--flat", "--export", clip.name, "--export-range", "0.5", "1.75")
        with wave.open(str(work / "reference.wav"), "rb") as full, wave.open(str(clip), "rb") as part:
            full.setpos(24000)
            if part.getnframes() != 60000 or part.readframes(60000) != full.readframes(60000):
                raise RuntimeError("The exported clip does not match the requested frames")
        stats = capture("processed", "--method", "pv", "--tempo", "125",
                        "--match", "reference.wav", "--export", "processed.wav")
        if float(stats["matchErrDb"]) < 0 or int(stats["eqSections"]) == 0:
            raise RuntimeError("Match EQ was lost after the transform")
        with wave.open(str(work / "processed.wav"), "rb") as wav:
            if wav.getnchannels() != 2 or wav.getsampwidth() != 3:
                raise RuntimeError("Expected 24-bit stereo")
            if abs(wav.getnframes() / wav.getframerate() - 3.2) > 0.02:
                raise RuntimeError("Export duration does not reflect the requested tempo")

        capture("missing", "missing.wav", expected=3)
        capture("write_error", "--export", "missing/output.wav", expected=4)
        protected = work / "existing.wav"
        protected.write_bytes(b"original contents")
        capture("range_error", "--export-range", "1.5", "4.5", "--export", protected.name, expected=4)
        capture("rounded_empty", "--export-range", "1", "1.000001", "--export", protected.name, expected=4)
        capture("match_error", "--match", "missing.wav", "--export", protected.name, expected=4)
        if protected.read_bytes() != b"original contents":
            raise RuntimeError("A failed export overwrote the destination")
        if list(work.glob(".mmathen-*")):
            raise RuntimeError("Export left temporary files behind")


if __name__ == "__main__":
    main()
