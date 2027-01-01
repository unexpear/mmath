#pragma once

#include "instrument_voice.h"
#include "export_file.h"
#include <atomic>
#include <optional>

namespace app::music {
inline constexpr int maxParts = 48, maxBars = 128, maxBeats = 4*maxBars, maxLength = 8;
// At maximum swing and tempo a legato release can cross one more eighth.
inline constexpr int carryTicks = 2*maxLength+1;
// Stored as numbers in score files. Append new styles after the existing ones.
enum Articulation { Natural, Legato, Staccato, Accent, Tremolo,
                    Swell, Crescendo, Diminuendo, RollUp, RollDown,
                    LetRing, Marcato, Breath, Vibrato, Tenuto, Spiccato,
                    Portamento, GraceUp, GraceDown };
inline constexpr const char* styles[] = {"Natural", "Legato", "Staccato", "Accent", "Tremolo",
                                         "Swell", "Crescendo", "Diminuendo", "Roll up", "Roll down",
                                         "Let ring", "Marcato", "Breath", "Vibrato", "Tenuto", "Spiccato",
                                         "Portamento", "Grace up", "Grace down"};
constexpr bool rolledChord(int style) { return style==RollUp || style==RollDown; }
constexpr bool graceNote(int style) { return style==GraceUp || style==GraceDown; }

struct Beat {
  int root = 0;        // MIDI, zero for rest
  int chord = -1;      // index in qualities, -1 for a single note
  int length = 1;      // quarter notes, or zero for a single eighth
  int touch = 75;
  int style = Natural;
  int ticks() const { return length ? 2*length : 1; }
  void enter(int pitch, bool eighth) {
    if (!root && eighth && length==1) length=0;
    root=pitch;
  }
  bool operator==(const Beat&) const = default;
};

struct Part {
  Voice voice = Voice::Piano;
  int level = 80, pan = 0;
  bool muted = false;
  std::array<Beat,maxBeats> beats{}, offbeats{};
  PlayerSettings player{};
  // Automatic parts use the pair's recording ID. Keep the player's settings
  // on the track while comparing the automatic sound and either source.
  bool automatic = false;
  Voice model() const {
    const auto* pair = voicePair(voice);
    return pair ? pair->model : voice;
  }
  Beat& at(int tick) { return (tick%2 ? offbeats : beats)[tick/2]; }
  const Beat& at(int tick) const { return (tick%2 ? offbeats : beats)[tick/2]; }
  int endTick(int start, int limit) const;
  int approachPitch(int tick, int style) const;
  bool acceptsStyle(int tick, int style) const;
  bool operator==(const Part&) const = default;
};

struct Arrangement {
  int bpm = 112, bars = 4, solo = -1;
  std::vector<Part> parts = std::vector<Part>(4);
  int humanize = 0, hall = 0;
  // Zero follows the main tempo. Explicit BPMs belong to the whole ensemble.
  std::array<int,2*maxBeats> tempo{};
  int swing = 50; // Percentage of a steady beat before the second eighth.
  int bpmAt(int tick) const { return tempo[tick] ? tempo[tick] : bpm; }
  bool shapeTempo(int from, int count, int start, int finish);
  bool operator==(const Arrangement&) const = default;
  bool valid() const;
  bool audible(int index) const;
  // Does the performed note begun at start continue into the target tick?
  bool carriesInto(int track, int start, int tick) const;
  int beatCount() const { return bars * 4; }
  int tracks() const { return static_cast<int>(parts.size()); }
  bool addTrack(int after, bool duplicate);
  bool removeTrack(int index);
  bool moveTrack(int index, int destination);
  // All tracks, or one track when part >= 0. Overlapping ranges are valid.
  bool copyBars(int from, int count, int to, int part = -1);
  // Only note starts inside the selection are edited. Reject the entire
  // transposition if even one chord would leave the keyboard.
  bool transposeBars(int from, int count, int semitones, int part = -1);
  bool rampTouch(int from, int count, int start, int finish, int part = -1, int middle = -1);
  bool setStyle(int from, int count, int style, int part = -1);
};

// Absolute frame boundaries, including the end of the last bar. Keep a
// snapshot during playback so edits cannot move the cursor over older audio.
struct BeatGrid {
  std::array<int,2*maxBeats+1> frame{};
  std::array<unsigned char,2*maxBeats> tempo{};
  int rate = 0;
  BeatGrid() = default;
  BeatGrid(const Arrangement& score, int sampleRate);
  int tickAt(int first, int last, double fraction) const;
  bool carriesInto(const Arrangement& score, int track, int start, int tick, bool includeHall=false) const;
};

Arrangement exampleArrangement();
Arrangement symphony();
std::vector<int> beatNotes(Beat beat);
const char* voiceName(Voice voice);

// Range is zero based and end-exclusive. End zero means the whole remaining score.
struct BarRange { int first = 0, end = 0; };
struct Audition { int track = -1, tick = 0; };
mmathen::WavData renderArrangement(const Arrangement& score, double a4, int rate,
                                   const std::atomic<bool>& cancel, BarRange range = {},
                                   std::atomic<float>* progress = nullptr, Audition note = {});
bool stageArrangement(const mmathen::WavData& audio, const std::string& path, ExportFile& file,
                      const std::atomic<bool>* cancel = nullptr);
bool saveArrangement(const Arrangement& score, const std::string& path);
std::optional<Arrangement> openArrangement(const std::string& path);
}  // namespace app::music
