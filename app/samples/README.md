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

## Small ensembles

These ten sounds combine existing recordings. Choose one under **Sound**
in Arrange or Music & tuner. Each note in a chord gets its own voicing.

| Sound | Recordings | Try it |
| --- | --- | --- |
| Chamber strings | Cello section, viola section and solo violin | Hold a chord around middle C. A firmer touch brings out the violin. |
| Pizzicato strings | Plucked double bass, cellos and violins | Alternate low bass notes with short upper chords. |
| Double reeds | Bassoon and oboe | Move from D3 to C4 to hear the oboe move from the upper octave into unison. |
| Low brass | Tuba, tenor trombone and French horn | Play a soft chord around G2, then repeat it with an accent for more trombone. |
| Mandolin trio | Mandola, Celtic Oval mandolin and A-50 mandolin | Strum above G3 to hear the three separate picks. |
| Mallet ensemble | Marimba, xylophone and glockenspiel | Play an ascending line from C4 to C6 to add wood and then bell attacks. |
| Low strings | Bowed double bass and cello section | Play D3, then C4. The bass moves from unison to the octave below the cellos. |
| Horn and winds | Bassoon, French horn and clarinet | Repeat a chord around A3. A firmer touch brings the horn forward. |
| Flute and harp | Concert harp and flute | Hold A4. The harp speaks first and fades away while the flute continues. Accents bring out the pluck. |
| Flute and violins | Violin section and flute | Climb from G4 to C5. The flute starts an octave above the violins and joins them in unison. |

The parts enter up to 12 ms apart. Short notes bring the attacks closer
together. Near a player's register limit, that instrument fades from
unison into a quieter octave over five semitones and drops out farther
away. At least one player keeps the written pitch, using the nearest
recording if the key is outside the recorded range. Touch changes the
balance as well as the level and brightness. Bowed and wind parts sustain
while plucked strings and mallets decay naturally.

## Mutes and damping

These four sounds use the existing recordings. Each note has its own
filters and envelope, so a new attack leaves ringing notes alone. The
filter frequencies and decay times are design choices for the effect.

| Sound | Source and treatment | Try it |
| --- | --- | --- |
| Felt piano | The grand piano gains a gentler hammer attack, fewer upper partials and a faster fade. | Play a soft broken chord, then repeat with a firmer touch to bring back some brightness. |
| Muted strings | The string ensemble keeps its register choices. Each bow enters more gradually, with reduced bridge resonance and high frequencies. | Hold a chord through a swell. |
| Muted trumpet | A low shelf reduces the lower partials. A resonance near 1.85 kHz brings out the upper partials, especially on accents. | Compare a short accented phrase with the open trumpet. |
| Damped harp | The concert harp keeps its pluck. Simulated hand damping shortens the ring to at most 360–520 ms depending on touch. | Alternate bass and treble notes for a clear, short accompaniment. |

## Unison duos and choirs

These sounds bring two or three recordings of the same instrument to
one pitch. The closest recording leads. Neighboring notes supply
different bow or breath attacks. Supporting parts recede when they need
a large pitch shift. All parts release together, even on short notes.

| Sound | Recordings | Try it |
| --- | --- | --- |
| Violin duo | Two solo violin notes | Hold G4 softly, then accent it to bring the lead bow forward. |
| Cello choir | Three cello section notes | Start on C3 and play more firmly to fill out the lower strings. |
| Flute duo | Two flute notes | Repeat A4 softly and firmly to hear the second flute join more closely. |
| Horn choir | Three French horn notes | Hold a chord around A3, then accent it to bring up the supporting horns. |

The small differences in entrance time and pitch motion are simulated.
Each part settles into its own gentle pitch variation during a hold.
The same take repeats exactly on playback and export.

## Low woodwinds

These four sounds simulate larger instruments using the existing
recordings. Play at concert pitch. A C4 in the score sounds as C4 on
all four instruments.

| Sound | Recorded source | Try it |
| --- | --- | --- |
| Alto flute | Flute, selected a fourth higher | Hold G3, then step up to C4. Raise Touch to bring out more breath and upper partials. |
| English horn | Oboe, selected a fifth higher | Play a slow melody around A3. Listen for the rounded reed tone as each note opens. |
| Bass clarinet | Clarinet, selected an octave higher | Repeat A2 softly, then firmly. Listen for the stronger reed edge above the low notes. |
| Contrabassoon | Bassoon, selected an octave higher | Hold A1 under a cello line, then try separated notes to hear the longer release. |

The renderer finds the closest recording to the higher source note
and shifts it to the requested pitch. Each sound has its own attack,
release, pitch movement and resonant filters. The recordings cover
only part of the keyboard, so extreme transpositions sound less natural.
