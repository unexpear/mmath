# MMathEn

MMathEn is a desktop music arranger, instrument practice tool and WAV
editor built on a C++20 audio and music library.

**[Two-page quick start (PDF)](docs/Quick-start.pdf)** ·
**[Desktop guide](docs/desktop-guide.md)** ·
[Keyboard shortcuts](docs/desktop-guide.md#keyboard-shortcuts) ·
[Troubleshooting](docs/desktop-guide.md#troubleshooting)

## Try the desktop app

Start MMathEn and press **F1** for searchable offline help. Type a task,
such as `step entry` or `loop bars`, then choose a **Go to** button.

- **Write music** with **Arrange → Blank**. Set **Step entry** to
  **Beat** and click a melody on the piano. Press **Space** to listen.
  Use **Passage** to copy bars, transpose a phrase or add a crescendo.
- **Hear the low woodwinds** in [Ember River](examples/arrangements/Ember-River.mmusic).
  Solo **Alto flute** and play bar 1. The first note rises from a quick
  grace note. The second slides up to A4. Try **Natural** on the second
  note and press **Hear** to compare. Turn Solo off for the English horn
  in bar 9, bass clarinet in bar 17 and contrabassoon in bar 21.
- **Hear a small section** in [Willow Dance](examples/arrangements/Willow-Dance.mmusic).
  The violin duo passes the tune to two flutes in bar 9. Listen for the
  cellos and horns in bar 17. Set **Swing** from 62% to 50% and replay
  the opening to hear the same notes with straight eighths.
- **Slow down the ending** in [Glass Garden](examples/arrangements/Glass-Garden.mmusic).
  Listen for the overlapping felt piano notes and the muted trumpet
  entrance in bar 5. Select bars 21–24 under **Passage → Shape tempo**,
  check **Use base tempo** and choose **Apply tempo** to hear a steady
  ending. **Ctrl+Z** brings the slowdown back.
- **Shape a sustained note** in [First Frost](examples/arrangements/First-Frost.mmusic).
  Try **Swell** on the low strings or **Roll down** on a harp chord.
  Use **Passage → Set style** to change several bars in one edit.
- **Try six small ensembles** in [Six Lanterns](examples/arrangements/Six-Lanterns.mmusic).
  Hear each group on its own, then listen to the combined arrangement
  from bar 13. [Harbor Lights](examples/arrangements/Harbor-Lights.mmusic)
  uses all six groups across a 32-track, 80-bar score.
- **Hear an orchestra** with **Arrange → Orchestra → Play mix**.
  Open [River Suite](examples/arrangements/River-Suite.mmusic) to
  explore a 24-part score. [Northwind](examples/arrangements/Northwind.mmusic),
  [First Light](examples/arrangements/First-Light.mmusic) and
  [Orchard Reel](examples/arrangements/Orchard-Reel.mmusic) are also editable.
- **Mix recorded and modeled sounds** in [Copper and Cedar](examples/arrangements/Copper-and-Cedar.mmusic).
  In **Arrange**, choose one instrument under **Sound**. For instruments
  with both sources, **Auto** chooses a lead for each pitch and blends
  compatible sounds. Choose **Edit player** to customize a part, then
  **Use on track** to hear that player in the score.
- **Practice** with **Play piano**, or choose **Music & tuner** and
  select your instrument. Enable **Microphone** for live tuning.
- **Edit a recording** by opening a WAV or choosing **Play demo**.
  Mark a phrase with **A** and **B** and turn on **Loop**.

Save a `.mmusic` score to keep editing your parts. Export a WAV for
listening in another app. The arranger supports up to 48 tracks and
128 bars. Ember River needs score version 8. Revision 16 opens scores
through version 7, including Willow Dance. Save a separate copy before
adding new sounds or styles to an older score.

![Search for step entry in the Arrange help panel](docs/images/help.png)

## Build from source

The desktop app requires CMake 3.25 or newer and a C++20 compiler.
CMake fetches pinned versions of SDL3 and Dear ImGui for the desktop
build and Catch2 for tests. From the project directory, run

```sh
cmake -S . -B build -DMMATHEN_BUILD_APP=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target mmathen_app mmathen_tests
ctest --test-dir build -C Release --output-on-failure
```

On a single-configuration Linux build, launch with `./build/mmathen_app`
or run `./build/mmathen_app --help` for command-line options.
Multi-configuration generators place the executable in the selected
configuration directory, for example `build/Release/mmathen_app.exe`.

For the standalone library, use the `mmathen_core` CMake target.
The [documentation index](docs/README.md) covers the music theory,
signal processing and validation work. See the
[desktop implementation notes](docs/37-d22-d30-desktop-app.md) for
audio routing, capture options and regression checks.

For Linux release packaging see [the release builder](tools/linux/linux-release.sh).
Run it with `--help` for the supported formats and base release requirements.

## License
MIT — see [LICENSE](LICENSE). Third-party components are listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md); music sources, reference
recordings, and the few CC BY-SA data files are listed in [SOURCES.md](SOURCES.md).
