"""Extract the mandolin family from John Maddock's CC0 PluckedStrings.sf2.

Use the 2013 SoundFont from https://musescore.org/en/node/23225. Its ICOP
and ICMT fields explicitly cover the recordings as well as the SoundFont.
The output preserves the original sample names and unprocessed 16-bit PCM.
"""

import argparse
from array import array
import hashlib
from pathlib import Path
import struct
import sys
import wave


SF2_SHA256 = "68b570ca837e2cbe3a933a6442e3a5ca28507963060a8db5de4d4f08f2bd7003"

# The sample name suffixes match the instrument zones' overridingRootKey.
# The shdr originalPitch field alone would report MIDI 60 for all of them.
FAMILIES = (
    ("tavy_mandolin", 55, 97),  # Mando Celtic Oval
    ("a50", 55, 94),            # Mando Gibson Oval
    ("tavy_mandola", 48, 91),   # Mandola Oval
    ("plck_wald", 38, 81),      # OM Oval (instrument named Waldzither)
)


def _chunks(data):
    """Yield RIFF chunks, skipping the padding byte after odd-sized chunks."""
    offset = 0
    while offset < len(data):
        tag, size = struct.unpack_from("<4sI", data, offset)
        offset += 8
        yield tag, data[offset:offset + size]
        offset += size + (size & 1)


def extract(sf2_path: Path, output_dir: Path) -> list[Path]:
    """Write the pinned bank's mono WAV files and return their paths."""
    bank = memoryview(sf2_path.read_bytes())
    if hashlib.sha256(bank).hexdigest() != SF2_SHA256:
        raise ValueError(f"Unexpected PluckedStrings.sf2 SHA-256 for {sf2_path}")

    # The verified RIFF sfbk file has separate sample data and preset lists.
    lists = {
        bytes(chunk[:4]): chunk[4:] for tag, chunk in _chunks(bank[12:]) if tag == b"LIST"
    }
    pcm = dict(_chunks(lists[b"sdta"]))[b"smpl"]
    headers = dict(_chunks(lists[b"pdta"]))[b"shdr"]
    samples = {}
    records = struct.iter_unpack("<20sIIIIIBbHH", headers)
    for name, start, end, _, _, rate, _, _, _, kind in records:
        samples[name.rstrip(b"\0").decode("ascii")] = start, end, rate, kind

    paths = []
    output_dir.mkdir(parents=True, exist_ok=True)
    for prefix, low, high in FAMILIES:
        for midi in range(low, high + 1):
            name = f"{prefix}_{midi}"
            start, end, rate, kind = samples[name]
            if kind != 1 or not 0 <= start < end <= len(pcm) // 2:
                raise ValueError(f"Invalid mono sample {name}")
            path = output_dir / f"{name}.wav"
            frames = pcm[2 * start:2 * end]
            # SoundFont stores little-endian samples. wave expects native order.
            if sys.byteorder == "big":
                frames = array("h", frames.tobytes())
                frames.byteswap()
            with wave.open(str(path), "wb") as out:
                out.setnchannels(1)
                out.setsampwidth(2)
                out.setframerate(rate)
                out.writeframes(frames)
            paths.append(path)
    return paths


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sf2", type=Path, help="decompressed PluckedStrings.sf2")
    parser.add_argument("output_dir", type=Path)
    args = parser.parse_args()
    paths = extract(args.sf2, args.output_dir)
    print(f"Extracted {len(paths)} recordings to {args.output_dir}")
