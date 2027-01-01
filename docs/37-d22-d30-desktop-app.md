# Desktop implementation and verification

For everyday use, see the [desktop guide](desktop-guide.md),
[printable quick start](Quick-start.pdf) or
[keyboard shortcuts](desktop-guide.md#keyboard-shortcuts).

## Startup and in-app help

With no source loaded, Analyzer offers **Arrange**, **Open score**,
**Play piano**, **Open tuner**, **Open WAV**, **Play demo** and
**Use microphone**. **Analyzer controls** shows the processing panels
without loading a file. Select Analyzer again to return to the start
screen while no source is active.

![Start screen with shortcuts for music and audio](images/start.png)

**F1** opens help at the current view or processing panel.
Search accepts multiple words in any order. While typing, Up and Down
browse results. **Ctrl+F** selects the query. **Esc** or **F1** closes
the panel. A **Go to** button opens the corresponding controls.
**Ctrl+O** opens the file picker for the current view. In Arrange,
**Ctrl+S** opens the score save dialog.

Run `mmathen_app --help` for the terminal usage guide. It runs before
display and audio initialization. The installed Linux executable is
named `mmathen`.

## Original engineering record

Original D30 verification covered 368/368 test cases (640,468 assertions) on MSVC Release+Debug, UCRT64 GCC Release+Debug, GCC-13 Release+Debug, Clang-18 Release+Debug, GCC ASan+UBSan (zero reports; test binary plus all 20 examples clean), Clang-18 TSan (zero reports) · Probes: 10/10 · App: builds with no warnings on MSVC /W4 /WX and
UCRT64 GCC -Wall -Wextra -Werror, and on Linux (WSL, GCC 13, Wayland via
WSLg); verified by window captures on Windows and Linux (below).

A cross-platform desktop application (SDL3 + Dear ImGui) for WAV files,
with playback, and for a microphone. It is an **optional build**
(`-DMMATHEN_BUILD_APP=ON`, off by default): the core library stays header-only
with zero dependencies. The desktop CI job builds the window and uses
SDL dummy devices to test file handling, instruments and score exports.
The core test matrix runs independently of SDL and ImGui.

## New code

| File | Contents |
|---|---|
| `sink/wav_reader.h` (D22) | `WavData`, `parseWav`, `readWavFile`: PCM 16/24/32, float32, EXTENSIBLE, chunk skipping; exact inverse of `WavSink`'s scaling; every error path typed |
| `core/spsc_ring.h` (D22) | lock-free single-producer/single-consumer ring (audio → UI samples) |
| `analysis/analyzer.h` (D22) | `BandAnalyzer`: streaming band levels with meter ballistics (instant attack, linear release, peak hold) |
| `core/triple_buffer.h` (D29) | lock-free newest-value hand-off (UI → audio settings), never torn |
| `app/engine.h` (D30) | the audio engine and its threading rules |
| `app/help_topics.h`, `app/help_panel.h` | Searchable offline topics, tool links, keyboard focus and responsive layout |
| `app/arrange_panel.h`, `app/arrangement.cpp` | Score editing, playback, persistence and rendering |
| `app/spectrum_app.cpp` (D30) | the UI; capture options for verification |
| `CMakeLists.txt` | `MMATHEN_BUILD_APP`: pinned SDL 3.4.16 (`fa2c02b…`) and Dear ImGui v1.92.9b (`f1cc2ae…`) via FetchContent; `SDL_X11_XTEST` off (unused, and SDL's configure otherwise fails on Linux hosts without libxtst-dev) |

Evidence: `[d22core]` (7 cases), with a byte-exact WAV round trip, every
accepted encoding and error path, the two-thread ring stress test, exact
release slopes and block-size invariance; `[d29tb]` (2 cases), where a
writer publishes 200,000 64-word structs, the reader sees no torn value,
never goes backwards, and always receives the newest (three runs clean).

## Engine (`app/engine.h`)

Chain, for both file and microphone:
EQ (`BiquadCascade`, up to 32 sections) → compressor → volume → limiter →
clip count → output + analyser.

- **Realtime rules**: the callbacks don't allocate, don't take locks of
  their own, and don't do I/O. The whole settings snapshot arrives through
  the triple buffer and is applied allocation-free (`setSections`,
  `setParams`), keeping filter and detector state.
- **No clicks**: seeks and loop seams go through `SpliceReader`; play and
  pause ramp over 5 ms; EQ, compressor and limiter on/off switches
  crossfade over 20 ms. The limiter always runs, and its "off" path is the
  input delayed by the same look-ahead, so latency never jumps.
- Structural changes (load, source rate, reader rebuild) happen with
  `SDL_LockAudioStream` held, which SDL also holds around the callback.

## UI (`app/spectrum_app.cpp`)

- **Playback** works with a WAV file or the built-in demo. Drag the waveform
  to seek. The **Shortcuts** button lists the keys for playback and looping.
  Stop returns to the beginning. Seeking while paused keeps playback paused.
- **Views**: a clickable whole-track spectrogram (click seeks, with a
  crossfade), 1/3-octave or octave bars with peak hold, a spectrum line
  with the exact EQ curve, a live scrolling spectrogram, level meters with
  a clip light, hover readouts (Hz, note ± cents, dBFS), and SVG export of
  the track spectrogram.
- **EQ tab**: graphic (10 octave bands, presets, *exact* solved gains);
  parametric (8 bands: peak, shelves, 12–48 dB/oct Butterworth cuts,
  band-pass, notch; draggable nodes, mouse wheel for Q); match (reference
  WAV at any rate, amount, relative floor; plot of wanted vs predicted
  change). Auto headroom subtracts the exact response maximum.
- **Dynamics tab**: compressor controls, gain-reduction bar, static curve;
  limiter controls, true-peak mode (D31), gain-reduction bar.
- **Export**: processed 24-bit stereo WAV through the playback engine's
  own code, loudness and true peak reported (D32).
- **Pitch/Time tab**: PSOLA or phase vocoder, ±12 semitones, 50–200%
  tempo, rendered on a worker thread; Revert.
- **Settings tab**: crossfade length and curve; analyzer resolution and
  floor.
- **Music & tuner** tracks one note at a time with pYIN. The analysis
  window adapts to the sample rate and instrument range. The tuner refines
  stable notes and compares them with the selected target.
- **Loudness** (D31): BS.1770 momentary, short-term, integrated, LRA and
  true peak of the output, with a reset.

## Working with a recording

In any view, use **Ctrl +** or **Ctrl -** to resize the text from 90% to
150%. Press **Ctrl 0** to return to the default. Text size changes last for
the current session.

| Control | Action |
|---|---|
| Space | Play or pause |
| J / L | Move back or forward five seconds |
| Shift + J / L | Move back or forward 0.1 seconds |
| A / B | Mark the start or end of a selection in Analyzer or Music & tuner |
| Loop | Repeat the selection, or the whole recording when no valid loop is set |
| Clear A-B | Remove the selection |

The marker times and selection length appear above the waveform. A loop
needs room for two crossfades. If the app reports a short selection, move
the markers farther apart or shorten the crossfade in Settings.

**EQ A** and **EQ B** hold two manual setups for the current session. The
first switch to B copies A. Try editing the bands in B and switching back
to A to compare. Each setup includes Graphic and Parametric bands, EQ
volume, routing, solver, bypass and automatic headroom. **Copy A to B**
or **Copy B to A** replaces the other setup. Match EQ uses the loaded
recording and pauses during microphone input.

**Repair** keeps one step of undo and redo. Applying a repair keeps the
playhead, pause state and selection. A failed repair preserves the previous
undo. Loading a different recording, rendering a pitch or tempo change,
or reverting to the original clears repair history, the noise profile and
the selection.

### Practicing with an instrument

Open **Music & tuner** and choose an **Instrument**. The app also accepts
the following launch options, with an optional recording path.

| Option | Starting view | Other tunings |
|---|---|---|
| `--tuner` | General music, chromatic | |
| `--piano` | Piano, A0 through C8 | |
| `--orchestra` | Orchestra keyboard with all four sections | |
| `--guitar` | Standard E | Drop D, Open G, Open D, Open C, Open E, DADGAD, Half step down, D standard, Drop C |
| `--bass` | Four-string standard | Four-string Drop D, five-string low B, six-string low B and high C |
| `--ukulele` | High G | Low G, Baritone |
| `--violin` | G3 D4 A4 E5 | |
| `--viola` | C3 G3 D4 A4 | |
| `--cello` | C2 G2 D3 A3 | |
| `--mandolin` | G3 D4 A4 E5 | |
| `--mandola` | C3 G3 D4 A4 | |
| `--double-bass` | E1 A1 D2 G2 | |

**Auto strings** finds the closest open string. On mandolin and mandola,
use **Auto courses** and pluck one string of each pair. Select an open string
or a spot on the **Fingerboard** to lock the target. **Chromatic** follows
the nearest note instead. The target and all preview tones use the A4
reference in **Tuning settings**.

String 1 is the top row. Position 0 is open. The board covers one octave
and uses semitone offsets for violin, viola, cello and double bass. Blue marks the
selected position. Green shows every position with the detected pitch.
**Hear note** plays your selection. **Hear open strings** plays each
string in order, ending with string 1. On a high-G ukulele this plays
G4, C4, E4, A4. On mandolin and mandola, **Hear open courses** plays
the four pairs from lowest to highest.

For a fingering diagram, open the **Chord library** on mandolin, mandola,
Standard E guitar, or High G or Low G ukulele. Mandolin and mandola share
24 fingerings. A shape sounds a fifth lower on mandola. Fret both strings
of each course together. **Hear chord** plays the displayed
voicing together. **Arpeggio** plays one note at a time, skipping muted
strings. The tuner measures a single pitch and cannot identify which
physical string you used.

### Playing the instruments

**Instrument** sets the tuner layout and chooses a matching sound. Use
**Sound** to change only the playback voice. For example, choose Piano,
turn on **Play on click**, then select Concert harp, Flute or Marimba to
play that sound from either keyboard. Guitar starts with steel strings.
Select Nylon guitar for a softer attack.

The app includes 428 recordings and works offline. Each key uses the
closest recorded pitch for each part, shifted to your A4 reference.
Choose **Mandolin** for the Celtic Oval or **Mandolin A-50** for the
Gibson Oval. Both have a separate recording at every position on the
fingerboard. Viola and cello use recordings of sections. Pitches outside
an instrument's usual register can sound less natural. For a steady tuning
reference without vibrato, choose **Pure tone**. General music starts
with this sine wave.

**Playing style** sets how strongly the next notes sound. Reduce **Touch**
to soften the attack and upper harmonics. **Note spacing** sets the
interval between successive attacks for arpeggios and open strings, from
150 to 900 ms. **Reset sound and style** restores the instrument's default
voice, touch and 400 ms spacing. The pure tone has a fixed attack.

On piano, choose a chord and inversion. Both keyboards show the voicing.
Use **Hear root tone**, **Hear chord tones** or **Arpeggio** to listen.
Enable **Play on click** to hear individual pitches when you select them
on either keyboard or a fingerboard. It starts off so you can explore
silently.

For guitar, ukulele, mandolin or mandola chords, **Strum** sweeps across the sounding strings
24 ms apart. This option is available with instrument sounds. **Hear chord**
starts all the notes together. Notes and chords last up to two seconds.
Arpeggios let successive notes ring into each other. **Stop tone** fades out a preview.
Playback resumes if it was active. A paused recording stays paused, and
the preview preserves its edits, selection and undo history.

### Scale practice

Open **Scale practice** below the keyboard in Music & tuner. Choose a
root and one of eight patterns. **Play up** and **Play down** use the
current sound, tuning and note spacing. Click a degree to hear it by
itself. Hover to check the corresponding piano key and frequency.

For roots above C7, practice moves down one octave so every note fits on
the 88-key keyboard. The chord selection keeps its original root.

### Playing the orchestra

Choose **Orchestra** in **Instrument**. Turn on **Play on click** and play
the keyboard, or choose a root, chord and inversion and press **Hear chord
tones**. The **Full orchestra** sound is also available on the fingerboard.

Open **Section mix** to set the levels of strings, woodwinds, brass and
percussion. **Solo** brings one section to full level and mutes the rest.
**Reset mix** restores the four default levels. Press **Hear mix** to
preview the current chord or selected fingerboard note and **Stop** to
end the preview. Changes take effect on the next preview.
The three ensemble choices in **Sound** provide strings,
woodwinds or brass independently of this mix.

For each note, the renderer picks instruments by register, doubles the note
in unison or at the octave and staggers entrances slightly. Percussion
uses timpani, marimba or glockenspiel by register. Use **Sound** to play
individual parts such as oboe or horn, or to compare sustained and
pizzicato strings. Keyboard pitches are in concert pitch.

The listening volume and mute apply to previews. A selected microphone
stays open, and the app keeps generated samples out of the analysis input.
Headphones help keep the physical microphone from picking up the speakers.

To check instrument selection, open strings, pitch offsets and silent input
with generated audio and SDL dummy devices, run
`python3 tools/real_audio/check_desktop_instruments.py --exe build/mmathen_app`.
Add `--quick` to sample one open string per instrument.

## Arranging a piece

Open **Arrange** or launch with `--arrange` to start with mandolin,
strings, pizzicato bass and flute. Choose **Orchestra** or launch with
`--symphony` to open [Northwind](../examples/arrangements/Northwind.mmusic).
Its 20 parts trade a melody over 24 bars. **Example** restores the small
starter score. **Blank** starts a four-bar score with one piano track
at 112 BPM. **Ctrl+Z** restores the previous score.

Set **Step entry** to **Beat** or **Eighth** to advance after clicking
a piano key. With Eighth, a fresh cell gets a half-beat note even if
you set the touch or playing style first. Existing holds survive edits.
**Off** keeps the selection in place. The cursor stays on the last valid
step at the end of a score. Left and Right move by one cell, or by a bar
with Shift. Up and Down select tracks. Delete or Backspace clears one
cell. Active text fields, popups and Tab navigation take priority.

Try [Harbor Lights](../examples/arrangements/Harbor-Lights.mmusic) for a
32-track orchestra across 80 bars. [Six Lanterns](../examples/arrangements/Six-Lanterns.mmusic)
introduces six small ensembles one at a time. [First Frost](../examples/arrangements/First-Frost.mmusic)
adds low strings, horn and winds, flute and harp, and flute and violins.
[Glass Garden](../examples/arrangements/Glass-Garden.mmusic) combines
felt piano, muted strings, muted trumpet and damped harp in a 12-part
score with a gradual slowdown in the closing bars.
[Willow Dance](../examples/arrangements/Willow-Dance.mmusic) features
the **Section players** across 32 bars. The duos combine two recordings
and the choirs combine three. Each recording enters at a slightly
different time and varies in pitch around the same written note.
[Ember River](../examples/arrangements/Ember-River.mmusic) passes a melody
from alto flute to English horn, bass clarinet and contrabassoon. These
four **Low woodwinds** adapt flute, oboe, clarinet and bassoon recordings
with different resonances and envelopes. Pitches are at concert pitch.
[River Suite](../examples/arrangements/River-Suite.mmusic)
is a three-minute piece with 24 tracks and 64 bars. Open the score or
drop it on the app. For shorter examples, try
[First Light](../examples/arrangements/First-Light.mmusic) or
[Orchard Reel](../examples/arrangements/Orchard-Reel.mmusic).

### Building a score

1. Set the tempo from 48 to 200 BPM and choose 1 to 128 bars of 4/4.
   At the slowest tempo 128 bars last 10 minutes and 40 seconds.
   Reducing the bar count preserves hidden notes, even after saving.
2. Select a row by name or use the track selector above the grid.
   **Add track** inserts an empty piano part after the selected one.
   **Duplicate** copies the part and its mix settings. Use **Up** and
   **Down** to reorder the parts. **Remove** deletes the selected part.
   The score supports 1 to 48 tracks.
3. Pick a cell, then choose a pitch on the keyboard. **&** marks the
   eighth note between two numbered beats. Choose **Voicing** for
   single notes or chords. **Beats** sets the maximum hold to half a
   beat or 1 to 8 whole beats. A line under a dash shows a hold. The
   next attack normally ends it. **Copy next** copies the cell one eighth note
   ahead. **Clear beat** removes the selected attack. **Clear notes**
   clears all tracks, including hidden bars.
4. Use **Go to bar** or the page buttons to move around. **Follow**
   keeps the current playback position in view. Manual page changes
   turn it off. Under **Passage**, set the first and last bars, choose
   a destination, and click **Copy bars**. The copy overwrites notes at
   the destination and extends the score if needed. Check **Selected
   track only** to copy a single part. In a one-track score, **Keep
   destination tempo** copies notes without replacing tempo marks.
   Use **Ctrl Z** and **Ctrl Y** to undo and redo edits.
5. For a key change, select **Transpose** under **Passage**. The whole
   edit is rejected if any chord tone would fall outside A0–C8. Unpitched
   percussion keeps its key mapping. **Shape dynamics** interpolates touch
   between the first and last attacks on a common timeline. Enable
   **Shape the middle** for a peak or dip. With three or more distinct
   attack times, the interior attack closest to the midpoint receives
   **Middle touch**. Ties go to the earlier attack. All parts follow
   the same two ramps. Notes started before the selection stay unchanged.
6. **Passage → Shape tempo** sets the first and last BPM for all tracks.
   The intermediate eighths follow a linear ramp rounded to whole BPM.
   Check **Use base tempo** and apply to clear the selected tempo marks.
   Copying all tracks replaces the destination marks, including rests.
   Copying one track leaves the tempo alone.

### Shaping the performance

Each part has a **Sound**, **Level**, **Pan** and **Mute**. **Solo**
temporarily overrides mute. Click it again to restore the mix. **Hear**
auditions the selected note in isolation, even on a muted track.
**Play on click** auditions each key as you enter notes.

Use **Touch** to vary the weight and brightness of individual notes.
With **Style**, choose **Natural** for the regular envelope, **Legato**
to overlap adjacent attacks, **Staccato** for short notes, **Accent**
for emphasis or **Tremolo** for repeated attacks. Try tremolo on the
Mandolin A-50 in bars 9–16 of Northwind. Bowed strings, winds and brass
can sustain for up to ten seconds. Plucks, piano and percussion retain
their recorded decay.

**Swell**, **Crescendo** and **Diminuendo** vary level and upper partials
within one note. **Roll up** and **Roll down** spread a chord in pitch
order, with a wider spread at a lighter touch. In **Passage → Set style**
you can apply any articulation to a whole range. Rolls skip single notes.
Use **Shape dynamics** to vary touch from attack to attack.

**Let ring** lets a note or chord keep sounding under later attacks
until its written end or natural decay. **Breath** tapers a note and
leaves a quarter of its length free, up to 140 ms. **Marcato** emphasizes
the attack, eases back and releases after four fifths of the written span.

**Vibrato** leaves the first 100 ms alone, then varies pitch on sustained
notes. Touch controls speed and depth. Unpitched percussion keeps its
original sound. **Tenuto** emphasizes the sustained part of the note.
**Spiccato** lifts the bow after half the written span or 140 ms,
whichever comes first.

Use **Portamento** on the second of two connected single notes. The
attack starts at the preceding pitch and slides to the new pitch.
The interval must be between one semitone and an octave. A gap,
Staccato, Breath, Marcato or Spiccato prevents the connection.
**Grace up** and **Grace down** insert a lighter semitone approach
from below or above within the note's first quarter. All three styles
keep the beat grid intact. Chords, unpitched percussion and unavailable
approach pitches play normally. **Passage → Set style** leaves those
cells unchanged when applying these styles.

At **Swing** 50% the eighths follow the tempo marks exactly. Higher
values delay each **&** by borrowing time from the second eighth. Try
67% for a long-short triplet rhythm. Even at the maximum of 75%, each
numbered beat starts at its original time. The cursor, one-note previews,
passage playback and full export use the same timing.

Raise **Humanize** to vary entrances, tone and emphasis. The variations
repeat on each playback and export. **Hall** adds stereo reflections.
Set it to zero for a dry mix.

### Playback and export

Press **Play mix** or Space to play. **Loop** repeats the score. To
rehearse a few bars, open **Passage**, select the first and last bars
and check **Play this range only**. Notes held into the passage continue
from the selected bar. With Hall enabled, the renderer feeds up to two
seconds of preceding music into the room before trimming to the range.
The playback cursor and tempo display follow the rendered take even
when you change the tempo while listening. Press **Stop** or Space to end playback. An
underlying recording resumes after the mix. Press **Play mix** again to
hear edits made during playback.

**Save** uses version 8 for Low woodwinds and the styles Portamento,
Grace up and Grace down (IDs 16, 17 and 18). The fields follow version 7.
Revision 16 opens scores through version 7. Passage dynamics write
ordinary touch values and need no format change.

Version 7 covers Swing above 50%, Section players, Vibrato,
Tenuto or Spiccato. The header appends an integer swing percentage
(50–75) after Hall. The rest of the layout follows version 6. Revision
15 opens scores through version 6. Older scores default to 50% swing.

Version 6 covers tempo marks, the four sounds in **Mutes
and felt**, Let ring, Marcato or Breath. After the header, a count
precedes that many pairs of zero-based eighth-note index and BPM.
Each entry sets one eighth, including in hidden bars. Unmarked eighths
use the header BPM. Track and event fields follow the version 5 layout.
Revision 14 can open scores through version 5.

Version 5 covers the four ensembles featured in First Frost, swells,
crescendos, diminuendos and rolls. It keeps version 4's layout and size limit.
Revision 13 can open scores up to version 4. The six ensembles introduced
in Six Lanterns use version 4, as do scores with more than 24 parts or bars
beyond 64, including hidden edits. Version 4 supports 48 tracks and 1,024
eighth notes per track. The size limit is 2 MiB. Versions 1–3 still open
with their original bounds. Smaller scores using earlier voices keep
version 3 for automatic parts, models and saved player settings, and
version 2 otherwise. Each track in versions 3 through 8 includes a
field count after its event count, followed by
quoted player keys and numeric values. An automatic part prefixes the
recording name with `Auto `. Existing names keep their original meaning.
Player settings stay with the track while comparing sources and take
effect when the player is selected. Older builds cannot read Auto parts.
See the [Player Builder guide](desktop-guide.md#use-player-builder).

Auto uses a per-pitch table generated by
[`calibrate_voices.py`](../tools/real_audio/calibrate_voices.py) from
the built-in recordings and models. It compares pitch, onset, level and
phase agreement. Compatible pairs can add a second layer at least 12 dB
below the lead. Tubular bells use the recording because individual partials
do not reliably indicate the perceived pitch. Unmeasured keys use the
recording. A held modeled pluck can use a longer render when its recording
is a poor match. Rebuild the calibration after changing the sample bank
or the default players. The offline probe requires NumPy.

**Export WAV** renders all active bars once at
48 kHz in 24-bit stereo with A4 at 440 Hz. It uses the score's mix,
including mute and solo. The rehearsal range, loop, listening volume,
analyzer effects and microphone have no effect on the export.

To render and capture both orchestral examples from the project folder, run

```sh
build/mmathen_app --symphony --export Northwind.wav --capture Northwind.png
build/mmathen_app examples/arrangements/River-Suite.mmusic --export River-Suite.wav --capture River-Suite.png
```

Use `python3 tools/real_audio/check_arrangements.py --exe build/mmathen_app`
to verify these renders, the new ensemble examples, the legacy score
format, the last eighth note of a 640-second score, the mixed-engine
example and recovery after an invalid file.

Run `python3 tools/real_audio/check_builder_audio.py --exe build/mmathen_app`
to check all 22 Player Builder previews and mute. The test records the
output from SDL's disk driver in a temporary directory. It checks for
distinct attacks and finite samples within the output range without
using a physical audio device.

### Exporting a clip

Set A and B, then choose **Settings → Export A-B**. The first frame at A is
included and the frame at B is excluded. The app processes the clip as a
standalone recording, so filters and dynamics start fresh and loudness
normalization uses just the clip. **Export WAV (24-bit)** still renders the
entire track. The Loop switch has no effect on export.

Choose **Cancel export** to discard a pending WAV render. WAV and SVG saves
require permission to create a temporary folder beside the destination.
The app replaces the destination only after the new file closes successfully.
It leaves symbolic links, directories and read-only destinations alone.

## Verification by capture

When combined, command-line processing runs the pitch or tempo change
first, then Match EQ, then WAV export. If a processing step fails, the app
skips the remaining steps. A capture can still contain a diagnostic
screenshot. Check the exit code to determine whether the run succeeded.

Capture and export destinations must be distinct from all input paths
and from each other, including the automatic text report and any inferred
WAV suffix. The app checks both artifacts for write and close errors.
Tuner monitoring bypasses processing while WAV exports retain the
requested effects. Score renders reject Analyzer settings. Microphone
mode accepts no input file or offline export.

| Exit code | Meaning |
|---|---|
| 0 | Capture and requested processing completed |
| 1 | Invalid options, conflicting file paths or startup failure |
| 2 | Screenshot or text report could not be saved |
| 3 | Audio source or device failure |
| 4 | Background processing or export failed |

Run `python3 tools/real_audio/check_desktop_workflow.py --exe build/mmathen_app`
with the path to the built executable. The check first verifies terminal help and invalid options without a
display. It then uses the demo and SDL dummy devices. It verifies the processed WAV, error codes and preservation of an
existing export destination after a failed match.

For a clip, pass `--export-range` with start and end times in seconds on
the rendered timeline. This example exports 1.25 seconds from the demo.

```sh
mmathen --capture demo.png --flat --export clip.wav --export-range 0.5 1.75
```

`mmathen_app --capture out.png [...]` runs a scenario, waits for any
background job, then saves the window and a statistics file. Measured on
MSVC Release, on the 4 s demo (three plucked strings):

| Scenario | Result |
|---|---|
| Graphic EQ, "Smile" | 10 sections, max boost +6.02 dB, auto headroom applied, 0 clips |
| Parametric example | 6 sections (a 24 dB/oct cut is 2), the dip node sits on the −6 dB curve |
| Compressor −30 dB, 6:1, with a seek | GR −4.9 dB, limiter GR −0.1 dB, 0 clips, seek crossfaded |
| PSOLA +4 semitones | worker render, track replaced, 0 clips |
| Match to `eq.wav` | 29 sections, predicted error reported (4.9 dB: one note matched to three) |
| Settings | tab renders; reader rebuild path |
| Microphone | "Access is denied" from the Windows privacy setting, shown in the status bar; the app keeps running |
| Linux (WSL, GCC 13) | same scenario as the first row: 133 analysis frames, 0 clips, loudness −26.0 LUFS integrated; the UI renders identically |
| Loudness readout (D31) | M/S/I/LRA/TP on the output; S reads "--" until 3 s have played |

## Later additions

D33–D38 added the Repair tab, de-esser, multiband, the ACGE graphic solver,
mid/side EQ targets, PGHI/hybrid pitch/time, a pYIN tuner, and linear-phase
and normalized export. See `39-d33-d38-repair-pitch-tsm-multiband.md`.

## Limits of the original verification

- Windows denied microphone access in the original test. Synthetic
  input checks exercise the processing path independently of physical
  device permissions and acoustic conditions.
- ThreadSanitizer (added after this record's first draft, option
  `MMATHEN_SANITIZE_THREAD`, CI job `tsan`) runs the whole suite clean,
  including both two-thread stress tests; a deliberate race was confirmed
  to be reported, so the clean result is meaningful. It covers the library
  primitives. The app's SDL callbacks aren't run under TSan (no audio
  device in CI).
- The match EQ is only as good as the material: tonal references with
  different notes produce large, honestly reported prediction errors.
