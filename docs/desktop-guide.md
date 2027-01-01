# MMathEn desktop guide

**Press F1** to get help for the view you are using. Type a few words,
such as `no sound`, `loop bars` or `tremolo`. Use the up and down arrows
in the search field to browse matches. **Clear** restores the full list.
Choose a **Go to** button to open the controls, or press **Esc** to return
to your work. The **A−** and **A+** buttons change text size across the app.

| I want to… | Start here |
|---|---|
| Hear music immediately | **Arrange → Orchestra → Play mix** |
| Write a melody | [Make your first score](#make-your-first-score) |
| Build up an orchestra | [Add parts and rehearse](#add-parts-and-rehearse) |
| Save my work or share audio | [Choose the right file](#choose-the-right-file) |
| Customize an instrument | [Use Player Builder](#use-player-builder) |
| Play the piano or tune a string | [Play and tune](#play-and-tune) |
| Loop, clean up or slow down a WAV | [Work with a recording](#work-with-a-recording) |
| Learn the controls | [Keyboard shortcuts](#keyboard-shortcuts) |
| Fix a problem | [Troubleshooting](#troubleshooting) |

Look beside **MMathEn** to change views. On a narrow window the view
buttons become a menu. Scroll inside the panel you want to move. If you
lose sight of the controls after zooming, press **Ctrl+0**.

## Make your first score

This exercise creates a two-bar piano part with a cello underneath it.
It works without a microphone or an existing recording.

1. Open **Arrange**. Save any work in progress, then choose **Blank**.
   You should see one **Grand piano** track with four empty bars.
   Set the bar count to **2**. Leave the tempo at 112 BPM.
2. Choose the first cell in bar 1. Below the grid, enable **Play on click**
   and set **Step entry** to **Beat**.
3. On the piano click **C4, E4, G4, E4**. Start at the white key marked
   C4. E4 is two white keys to its right and G4 is two more. Each click
   writes a note and moves to the next beat.
4. Choose **Passage**. Set **First bar** and **Last bar** to 1 and
   **Copy to bar** to 2. Click **Copy bars**. The second bar now
   repeats the first.
5. Choose **Add track** and change the new track's **Sound** to
   **Cello section**. Set **Step entry** to **Off**. Select the first
   cell in bar 1, click C4, then **- octave**. Set **Beats** to 8.
   You should see C3 with a line underneath the following cells.
6. Click **Play mix** or press **Space**. The piano phrase repeats over
   one sustained cello note. Press **Space** to stop. Choose **Save**
   and give the piece a name.

To add a quicker passage, set **Step entry** to **Eighth**. Each click
moves one cell and gives a fresh empty cell a half-beat note. **Beat**
moves two cells. **Off** lets you try different pitches in one cell.
You can set **Touch** and **Style** before choosing a pitch. A longer
hold you set in advance stays in place.
At the end of the piece, increase the bar count to keep writing.

### Read and edit the grid

- Each row is an instrument part. Each bar has four numbered beats.
  The **&** marks the second eighth of each beat. **Swing** moves it later.
- A dash means no new attack. A line below the dash means the previous
  note continues. **Beats** sets a maximum duration of half a beat
  or 1 to 8 whole beats. The next attack normally ends the hold.
  Use **Let ring** on the earlier note to let it overlap the next one.
  The note still fades when the instrument runs out of sound.
- **Voicing** turns a single pitch into a chord. **Hear** plays the
  selected cell alone. **Copy next** copies it one cell to the right.
  **Clear beat** removes the selected attack.
- **Touch** shapes the attack. Use **Legato** to join notes,
  **Staccato** for short notes, **Accent** for emphasis and **Tremolo**
  for repeated attacks. Try tremolo with **Mandolin A-50**. A long hold
  alone lets a plucked note fade naturally.
- **Portamento** slides into the selected note. Enter two different
  single notes up to an octave apart. Let the first reach the second,
  then set **Style** on the second. **Hear** includes the slide even
  when you start there. A rest, chord or detached stroke breaks the slide.
- **Grace up** starts a semitone below the note. **Grace down** starts
  a semitone above it. The brief, softer note takes time from the start
  of the selected cell. The next beat stays in place.
- Use **Breath** on the last note of a wind phrase for a gentle release
  and a short pause. **Marcato** gives a strong attack and leaves the
  last fifth of the note empty. Try it on repeated brass notes.
- Try **Vibrato** on a held violin or flute note. The pitch starts to
  move after the attack. Raise **Touch** for a faster, wider vibrato.
  **Tenuto** gives weight to the full note. **Spiccato** lifts the bow
  quickly between notes. Try it on a run of eighths.
- **Clear notes** clears every part, including hidden bars, and keeps
  the instruments and mix settings. **Blank** starts over with one
  piano track. **Ctrl+Z** restores the previous score.

### Make a held note grow or fade

Set **Sound** to **Horn and winds**, choose a note near middle C and set
**Beats** to 4. Choose **Swell** under **Style** and click **Hear**. The
note builds to a brighter sound, then softens. Try **Crescendo** to build
through the hold or **Diminuendo** to start strong and ease off. **Touch**
sets the strength of the loudest part. Plucked strings still decay naturally.

For a harp or piano chord, choose a chord under **Voicing** and select
**Roll up** or **Roll down**. The notes enter from low to high or high
to low and ring together. Lower **Touch** for a slower roll. A single
note keeps its regular attack.

## Add parts and rehearse

The arranger accepts 1 to 48 tracks and 1 to 128 bars of 4/4 at 48 to
200 beats per minute. At 48 BPM the longest score lasts 10 minutes and
40 seconds. The duration beside the tempo updates as you edit.

Select a track by its row or the menu above the grid. **Add track** inserts
a piano part after it. **Duplicate** copies the notes and mix settings.
Change **Sound** on the copy to double a melody with a different instrument.
Use the **Up** and **Down** buttons to reorder parts. The arrow keys
change the selection without reordering anything.

| Control | What to listen for |
|---|---|
| Level and Pan | Lower accompaniment until the melody is clear. Negative pan moves left, positive moves right. |
| Mute and Solo | Solo one part to check it. Click Solo again to restore the other parts and their mute settings. |
| Humanize | Small variations in entrances, attack and emphasis. They repeat consistently on export. |
| Swing | 50% gives straight eighths. At 67%, the first eighth lasts about twice as long as the second. The beat and bar lengths stay fixed. |
| Hall | Stereo room reflections. Start low and add more if the parts feel disconnected. |

**Play mix** plays the score as it was when you pressed the button.
Press it again to hear later edits. If a recording was playing underneath,
it resumes when the mix ends. Choose **Pause recording** to keep the
recording paused while the mix continues.

### Repeat or edit a passage

1. Open **Passage** and select the first and last bars. Both are included.
2. To rehearse, enable **Play this range only**, then **Loop** and
   **Play mix**. Clear the range checkbox to play the entire score again.
3. To repeat written music, choose **Copy bars** and set **Copy to bar** to the first destination
   bar. Select **Selected track only** for one part, or leave it clear
   for the whole ensemble. **Copy bars** overwrites destination notes and
   extends the score if needed. Copying all tracks also replaces the
   destination tempo changes. A selected part keeps the destination tempo.
   With one track, use **Keep destination tempo** to copy only the notes.
   Undo works even when the ranges overlap.

Use the menu below the range to edit notes. **Selected track only**
limits the change to the current part. Leave it clear to include all
tracks, even muted ones. Only notes starting inside the range change.

- **Transpose** moves the passage up or down by semitones. Try +12 to
  move a melody up an octave. The drum kit, snare and sleigh bells keep
  their original keys. If a note or chord would go outside A0–C8, the
  whole passage stays unchanged so you can choose a smaller shift.
- **Shape dynamics** sets the touch of each attack. Try **First touch**
  at 40% and **Last touch** at 90% for a crescendo. Reverse the values
  for a diminuendo. Simultaneous attacks share the same touch. A single
  attack uses the first value. Track levels, notes and styles stay intact.
  For a phrase that builds and relaxes, turn on **Shape the middle**
  and try 40%, 90%, 50%. The middle lands on the attack closest to
  halfway between the first and last attacks. Two attack times use only
  the endpoints. **Ctrl+Z** undoes the entire change.
- **Set style** changes eligible attacks starting in the passage.
  Slides and grace notes skip chords and unpitched drums. Slides also
  skip gaps, repeated pitches and jumps larger than an octave.
  Try **Swell** on the low strings or **Roll up** on the harp. Rolls leave
  single notes alone. Choose **Natural** to clear the articulation.

Choose **Apply transpose**, **Apply dynamics** or **Apply style**, then press **Space**
to listen. **Ctrl+Z** undoes the whole edit.

**Go to bar** and the page buttons move around the piece. **Follow**
keeps the current playback position visible. Moving manually turns it off.
Reducing the number of bars hides later music. Increase the count to
bring it back, even after saving and reopening the file.

### Speed up or slow down together

1. In **Passage**, choose the first and last bars, then **Shape tempo**.
2. Set **First BPM** to 104 and **Last BPM** to 80. Choose **Apply tempo**.
   All parts slow down together in eighth-note steps. Set both numbers
   equal to hold a steady tempo in those bars.
3. Press **Space** to hear the change. **Playing** shows the tempo of the
   take you hear. While stopped, **Cell** shows the selected eighth's
   tempo when the score has tempo changes. Restart the mix to hear edits.

The main BPM slider sets the tempo for unmarked bars. To return a passage
to that setting, check **Use base tempo** and choose **Apply tempo**.
The range also remembers notes and **Hall** reflections that begin just
before it. **Hear** still isolates the selected attack.

### Explore the examples

Open **Ember-River.mmusic** and loop bars 1–2. Solo **Alto flute**.
Choose the first F4 and press **Hear** for a grace note from below.
Select A4 on beat 2 to hear the slide. Switch **Style** to **Natural**
and press **Hear** again, then undo. Turn Solo and the rehearsal range
off. The melody passes to **English horn** at bar 9, **Bass clarinet**
at bar 17 and **Contrabassoon** at bar 21. All four return at bar 25.
Find them under **Sound → Low woodwinds**. These voices adapt existing
flute, oboe, clarinet and bassoon samples. Enter the pitch you want to
hear on the piano, even for a transposing instrument.

Open **Willow-Dance.mmusic** and loop bars 1–4. Solo **Violin duo**.
Follow the quick **Spiccato** strokes into the sustained **Vibrato** in
bar 2. Choose **Solo violin** and set **Source** to **Recording** to
compare the original sound. Undo both changes to return to the duo.
Turn Solo off and move **Swing** from 62% to 50% to hear how the
mandolin lines up with the violins. Undo and play the whole piece.
The **Flute duo** takes over in bar 9, **Cello choir** and **Horn choir**
answer each other in bar 17 and the sections come together in bar 25.
Find all four sounds under **Sound → Section players**.

Open **Glass-Garden.mmusic**. Solo **Felt piano** and listen to the
overlapping notes in bar 1. Add the other parts back to hear **Damped
harp** answer the piano, **Muted strings** enter in bar 3 and **Muted
trumpet** enter in bar 5 and return in bar 17. The ending slows to 62 BPM.
These four sounds use the existing recordings. Look under **Mutes and
felt** in Music & tuner and try a soft touch, then a firm one.

Open **First-Frost.mmusic** to hear four of the ten small ensembles.
In bar 1 the flute holds the note after the harp attack. Low strings
enter in bar 2, horn and winds in bar 5, then flute and violins in bar 9.
Solo the concert harp to hear the rising and falling rolls. Compare a
long note on the modeled harp with a short one, then change **Mute speed**
in **Edit player** and apply it with **Use on track**.

Open **Six-Lanterns.mmusic** to hear the other six groups. Each takes
two bars alone, starting with chamber strings, then double reeds,
pizzicato strings, low brass, mandolin trio and mallet ensemble. All six
play together from bar 13. Choose them under **Sound** in Arrange or
Music & tuner. Try the same chord at two different touch levels to hear
how the balance changes.

**Harbor-Lights.mmusic** has 32 parts over 80 bars. Listen for the
mandolin trio at bar 17, the storm at bar 41 and the duet in bar 49.
The opening theme returns in E major at bar 65. Try looping bars 65–72.

Choose **Example** for the four-part starter. **Orchestra** loads
*Northwind*, a 20-part score lasting about 55 seconds. Try soloing the
oboe in bars 1–4, then the mandolin in bars 9–16.

Open **River-Suite.mmusic** for a 24-track piece lasting about 3 minutes
and 3 seconds. Try bars 17–24 to hear the mandolin and marimba trade
phrases. In the portable Linux archive, look in the **arrangements**
folder. Ubuntu and Arch packages place the examples under
`/usr/share/doc/mmathen/arrangements`. Inside the Flatpak they are under
`/app/share/doc/mmathen/arrangements`. Save edits in your own Music folder.

## Use Player Builder

In **Arrange**, choose one instrument under **Sound**. The menu groups
14 pairs of recorded and modeled sounds. You only need one track for each
part. The two mandolins, mandola, ensembles and other distinct sounds
remain separate choices.

**Auto** is the starting point for a new paired instrument. It selects
the lead sound for each note, even in a chord. When tuning and timing
agree, it blends in a quieter second sound. For a held pluck it also
considers how long the string rings. Older scores keep their original
sound until you change **Source**.

To compare, select a note, change **Source** and press **Hear**. Choose
**Recording** or **Player** to hear either source alone. For viola and
cello, the recordings are sections and the modeled players are soloists.
Switching sources keeps your player settings. Auto uses the built-in
sounds, so select **Player** or **Solo player** to hear your edits.

1. Open **Copper-and-Cedar.mmusic** from the **arrangements** folder
   to hear a modeled sax, cello and drum kit with recorded mandolin, piano
   and bass. In **Arrange**, select the track you want to change.
2. Select the cello track and choose **Edit player**. Move **Bow pressure** and
   press **Compare**. Listen for the built-in player first and your version
   after a short gap. Use **Stop** to end the preview. An open recording
   stays in place. The first preview may take a moment to render.
   **Revert to track** restores the settings you opened.
3. Choose **Use on track**. The selected part keeps its notes and mix.
   Press **Space** to hear it, or **Ctrl+Z** to reverse the change.
4. Choose **Save** in Arrange to keep those settings with the score.
   Later edits to the player library leave your score unchanged.
   To change that part again, apply the edited player to the track.

The arranger generates and reuses model notes for nearby pitches. Its grid
sets the entrances, note lengths and articulations. Player Builder can also
demonstrate phrase-level effects such as continuous fatigue. These effects
can differ from notes played on the grid.

### Play the drum kit

On **Model drum kit**, try the seven white keys from C4 through B4 in order.
They play kick, snare, floor tom, middle tom, high tom, closed hi-hat and
crash. The black keys D♯, G♯ and A♯ open the hi-hat. The same layout repeats
in other octaves, with standard drum pitches taking priority. The desktop
uses fast models of drum and cymbal resonances for interactive playback.

### Keep and share players

Under **My players**, give a player a name and select **Save**. Choose it
and press **Load** to use it later. **Export** writes a single `.mmplayer`
file. **Import** reads player files and offers choices if names clash.
On a narrow window use the **Shape player** and **My players** buttons
to switch panels. If you close the app after editing both a player and
a score, check the prompt before discarding either.

On Linux the default library is `$XDG_CONFIG_HOME/mmathEn/players.txt` or
`~/.config/mmathEn/players.txt`. The previous library is kept as
`players.txt.bak`. To try a separate collection or preview a particular
instrument from the terminal, use

```sh
mmathen --builder drum_kit --builder-play
mmathen --players ./players.txt --builder-load "cello:Warm"
```

## Choose the right file

| Goal | What to use |
|---|---|
| Edit the instruments, notes and mix later | **Arrange → Save** writes a `.mmusic` score. |
| Listen in another player | **Arrange → Export WAV** writes the active bars once in 48 kHz, 24-bit stereo. |
| Write a processed recording | **Analyzer → Settings → Export WAV (24-bit)** writes the entire recording. |
| Save a short practice clip | Set A and B, then choose **Analyzer → Settings → Export A-B**. |

Keep both the score and the WAV if you want to edit the music later.
Open a score with **Open score**, **Arrange → Open** or drag it onto the
window. This build opens versions 1 through 8. Save under a new name
to keep a copy for an older app. The app checks hidden edits too.

| Score contains | Earliest format used when saving |
|---|---|
| Low woodwinds, Portamento, Grace up or Grace down | Version 8, newer than revision 16 |
| Swing above 50%, Section players, Vibrato, Tenuto or Spiccato | Version 7, newer than revision 15 |
| Tempo changes, Let ring, Marcato, Breath, Felt piano, Muted strings, Muted trumpet or Damped harp | Version 6, newer than revision 14 |
| Low strings, Horn and winds, Flute and harp, Flute and violins, a note swell, crescendo, diminuendo or rolled chord | Version 5, newer than revision 13 |
| Other small ensembles, more than 24 tracks or edits beyond bar 64 | Version 4 |
| Auto, a modeled voice or saved player settings | Version 3 |
| Earlier recorded sounds and standard note styles | Version 2 |

**Shape dynamics** writes touch values across different notes. It works
in earlier formats. **Set style → Crescendo** changes the sound during
each note and needs version 5.

Drop one file at a time. If the current score has unsaved changes, choose
**Save and open** to save your draft first. **Cancel** keeps you in the
current score. **Discard and open** switches without saving. If a save
fails or you cancel the picker, the draft stays open.

If adding the file extension would replace an existing file, check the
full path before choosing **Replace file**. If you edited the score while
the picker was open, choose Save or Export again for the current version.

A score export includes mute, solo, pan and levels. It ignores the
rehearsal range and Loop. An Analyzer export includes the processing
settings. The listening volume and **Mute sound** never affect either
export. Choose a new filename to keep the original recording.

## Play and tune

Choose **Music & tuner**. **Instrument** changes the layout and default
sound. **Sound** lets you try another voice in the same layout.

- **Piano** and **Orchestra** have keyboards. Turn on **Play on click**.
  Try **Hear chord tones**, **Arpeggio** or **Scale practice**.
  With **Full orchestra**, choose **Section mix** to adjust strings,
  woodwinds, brass and percussion. **Reset mix** restores the balance.
- On a string instrument, click a **Fingerboard** position to set a target.
  Position 0 is an open string. Blue marks your choice and green shows
  positions matching the detected pitch. Try **Hear note** or **Hear
  open strings**. On mandolin and mandola each pair is called a course.
- To tune, select **Microphone** and check **Device**. Choose your tuning.
  Play one string at a time, damping the others. **Auto strings** or
  **Auto courses** follows the nearest open target. **Chromatic** follows
  the nearest note. Negative cents mean flat, so raise the pitch. Positive
  cents mean sharp, so lower it. Aim for zero.
- The microphone feeds analysis without playing live input through your
  speakers. Choose **Recording** to disconnect it. If a pitch seems
  consistently offset, check A4 under **Tuning settings**. The arranger
  uses A4 at 440 Hz.

## Work with a recording

Choose **Open WAV** or **Play demo** on the start screen. The waveform
beside the time display covers the whole track. Click or drag to seek.
Press **Space** to pause and resume. **Stop** returns to the start.

**Practice a phrase.** Press **A** at the start and **B** at the end,
then turn on **Loop**. Use **Shift+J** and **Shift+L** for fine positioning.
The selected clip includes A and stops just before B. **Clear A-B** removes
the markers. With Loop enabled and no valid markers the whole file repeats.

**Compare tone.** In **EQ**, try **Graphic** to adjust broad frequency
ranges. In **Parametric**, drag an enabled point on the spectrum and use
the wheel over it to change Q. Higher Q narrows the affected range.
Set up **EQ A** and switch to **EQ B** to make a copy the first time.
Adjust B and switch between them. **Match** uses a second WAV as a
tonal reference. In **Dynamics**, lower the compressor threshold to
reduce loud peaks. Check gain reduction while a loud section plays.

**Slow it down.** In **Pitch/Time**, leave Pitch at zero and set Tempo
to 75%. Choose **PSOLA** for a solo line or try **Hybrid** for a full mix.
Press **Render**. **Revert to original** restores the source audio.

**Reduce noise.** Mark noise alone with A and B. In **Repair**, choose
**Learn noise profile** and then **Apply noise reduction**. For a short
unwanted sound, Shift-drag a box on the whole-track spectrogram and
choose **Apply to box**. You can undo and redo one repair. Export a
copy before rendering a pitch or tempo change or opening another file.

**Reference recordings** compares measured notes or words against
known labels. It needs an optional prepared collection. Open its
`reference-suite.tsv` and keep the folder structure intact. Regular WAV
files open in Analyzer without a reference collection.

## Keyboard shortcuts

| Where | Keys | Action |
|---|---|---|
| All views | F1 / Esc | Toggle Help / close Help |
| Help | Ctrl+F, Up / Down | Focus search, browse results while typing |
| All views | Ctrl with + or −, Ctrl+0 | Resize text from 90% to 150%, reset to 100% |
| All views | Ctrl+O | Open a WAV, score or reference suite for the current view |
| Recording | Space, J / L | Play or pause, seek back or forward 5 seconds |
| Recording | Shift+J / Shift+L | Seek back or forward 0.1 second |
| Analyzer or Music & tuner | A / B | Set the start or end marker |
| Arrange | Space, Ctrl+S | Play or stop the mix, save a score |
| Arrange | Left / Right, Shift+Left / Right | Move one cell, move one bar |
| Arrange | Up / Down, Delete or Backspace | Change tracks, clear the selected cell |
| Arrange | Ctrl+Z / Ctrl+Y | Undo or redo an edit |

Use **Tab** to focus controls and **Enter** to activate a focused button.
Playback and editing shortcuts give way to text entry and popups. If the
arrow keys are navigating controls, click a grid cell to resume editing.

## Troubleshooting

| Symptom | What to check |
|---|---|
| The meters move but I hear nothing | Unmute at the top, raise listening volume and check the system output device. Live microphone analysis is silent. Try the demo. |
| Play mix is unavailable | Enter a note inside the active bars. Check the passage, track levels, mute and solo. Wait for a render to finish. |
| A note ends early | Look for another attack on that track. For a sustained line, try a bowed string or wind. Plucks fade naturally. |
| The tuner stays still | Check microphone permission, choose **Refresh**, select the correct Device and check the level. Try one clear note. |
| The loop skips my phrase | Put A before B. Move them farther apart or shorten the crossfade in Settings. |
| Export is unavailable | Open a recording or switch from Microphone to Recording. For a score, use Arrange's own Export WAV. |
| A save fails | Choose a new file in a writable folder. The app needs room and permission to create a temporary file beside the destination. |

For terminal options run `mmathen --help`. To render the orchestral
example and leave a picture of the editor, run

```sh
mmathen --symphony --export Northwind.wav --capture Northwind.png
```

The capture waits for the render, writes a PNG and a text report, and
exits. Keep the input, WAV, PNG and its `.png.txt` report at separate
paths. Use recording effects on a WAV input. Arrange renders its own mix.
Without **--capture**, the desktop stays open.
