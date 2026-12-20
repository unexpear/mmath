# Desktop instrument recordings

The desktop app uses 428 individual notes from the CC0 collections listed
in [NOTICE.txt](NOTICE.txt). The [manifest](sources.tsv) gives each source
URL, WAV file SHA-256, cache name, MIDI note and pitch offset in cents.
Positive offsets indicate a sharp source. GitHub URLs include a pinned revision.
Only the Martin HD-28 recordings from instrument 026 are used from the Discord
SFZ GM Bank. Other instruments in that repository have their own terms.

The bank contains mono 24 kHz, signed 16-bit big-endian PCM. Each entry in
`index.inc` names the voice, the corrected MIDI pitch, the frame offset and
the frame count. The last word has zero padding if necessary. CMake embeds
the bank in the executable. The core library does not depend on it.

## Rebuilding the bank

Normal builds use the checked-in files directly. To reproduce them in a
separate directory, run the following from the project root with Python
3.12, NumPy 2.5.5, SciPy 1.18.1 and SoundFile 0.14.0. Downloading the
mandolin family also requires the `7z` command.

```sh
python3 tools/real_audio/prepare_instruments.py /tmp/mmath-raw-notes --download --output /tmp/mmath-bank
cmp /tmp/mmath-bank/instruments.pcm app/samples/instruments.pcm
cmp /tmp/mmath-bank/index.inc app/samples/index.inc
```

For the two mandolins and mandola, the script downloads John Maddock's
[Plucked Strings archive](https://dl.dropboxusercontent.com/s/fyy06nxzvt4d9s6/PluckedStrings.7z)
once. It checks the archive and SoundFont hashes, then extracts the original
PCM into WAV files using the sample names in the SoundFont. The manifest
selects 34 consecutive notes per instrument, covering the open courses
through fret 12 of the highest course.

Omit `--download` to work from cached recordings. The script checks the
original bytes, mixes the channels to mono, removes rumble, trims leading
silence, compensates for the pitch offset and sets the level using the
loudest 80 ms. The maximum retained duration is 2.35 seconds. A brief fade
at each end prevents clicks.

The root notes were checked against the recordings. The harp and piano sets
use different octave numbering. The lowest piano recording, labeled A#-1
in the source, sounds at A0. Pitch offsets were estimated from the partials
of the sustained notes and checked against periodicity and harmonic energy
over several windows. For timpani and tubular bells, the tuning follows
the lower resonance after the strike. Acoustic recordings retain their pitch changes,
including vibrato and piano inharmonicity. Pure tone remains available as
an independent reference.

The runtime uses the closest recorded root for each part. Touch adjusts
level, attack and brightness on the same recorded layer. The string,
woodwind and brass ensembles select two parts per note by register.
The second part enters slightly later in unison or an octave away.
Full orchestra combines all three ensembles with a pitched percussion
part. Section levels apply to this combined sound only.
