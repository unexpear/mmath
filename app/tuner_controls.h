#pragma once
// Presentation/target helpers adapted from StandardTune (MIT); see
// third_party/standardtune. The pitch detector never receives these targets.
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "chord_shapes.h"

namespace app::tuner {
enum Instrument {
  General, Piano, Guitar, Bass, Ukulele, Violin, Viola, Cello, Mandolin, Mandola, DoubleBass, Orchestra
};
struct InstrumentInfo { const char* name; const char* option; bool fretless = false; };
inline constexpr InstrumentInfo instruments[] = {
  {"General music", "--tuner"}, {"Piano", "--piano"}, {"Guitar", "--guitar"},
  {"Bass", "--bass"}, {"Ukulele", "--ukulele"}, {"Violin", "--violin", true},
  {"Viola", "--viola", true}, {"Cello", "--cello", true}, {"Mandolin", "--mandolin"},
  {"Mandola", "--mandola"}, {"Double bass", "--double-bass", true}, {"Orchestra", "--orchestra"}
};
inline constexpr bool isCourseInstrument(int instrument) {
  return instrument == Mandolin || instrument == Mandola;
}
inline int instrumentForOption(std::string_view option) {
  for (int i = 0; i < static_cast<int>(std::size(instruments)); ++i)
    if (option == instruments[i].option) return i;
  return -1;
}

// Physical order from the highest numbered string to string 1. This is
// deliberately not sorted by pitch (a high-G ukulele is re-entrant).
struct Tuning {
  const char* name;
  std::array<int, 6> midi;
  int strings = 6;
  int instrument = Guitar;
};
inline constexpr Tuning tunings[] = {
  {"Standard E", {40, 45, 50, 55, 59, 64}},
  {"Drop D", {38, 45, 50, 55, 59, 64}},
  {"Open G", {38, 43, 50, 55, 59, 62}},
  {"Open D", {38, 45, 50, 54, 57, 62}},
  {"Open C", {36, 43, 48, 55, 60, 64}},
  {"Open E", {40, 47, 52, 56, 59, 64}},
  {"DADGAD", {38, 45, 50, 55, 57, 62}},
  {"Half step down", {39, 44, 49, 54, 58, 63}},
  {"D standard", {38, 43, 48, 53, 57, 62}},
  {"Drop C", {36, 43, 48, 53, 57, 62}},
  {"4-string standard", {28, 33, 38, 43}, 4, Bass},
  {"4-string Drop D", {26, 33, 38, 43}, 4, Bass},
  {"5-string low B", {23, 28, 33, 38, 43}, 5, Bass},
  {"6-string low B / high C", {23, 28, 33, 38, 43, 48}, 6, Bass},
  {"High G", {67, 60, 64, 69}, 4, Ukulele},
  {"Low G", {55, 60, 64, 69}, 4, Ukulele},
  {"Baritone", {50, 55, 59, 64}, 4, Ukulele},
  {"Standard G D A E", {55, 62, 69, 76}, 4, Violin},
  {"Standard C G D A", {48, 55, 62, 69}, 4, Viola},
  {"Standard C G D A", {36, 43, 50, 57}, 4, Cello},
  {"Standard G D A E", {55, 62, 69, 76}, 4, Mandolin},
  {"Standard C G D A", {48, 55, 62, 69}, 4, Mandola},
  {"Standard E A D G", {28, 33, 38, 43}, 4, DoubleBass},
};
inline constexpr int defaultTuning(int instrument) {
  for (int i = 0; i < static_cast<int>(std::size(tunings)); ++i)
    if (tunings[i].instrument == instrument) return i;
  return -1;
}

// The last two slots of each four-string shape are unused.
inline constexpr Shape ukuleleShapes[] = {
  {"C",  {0,0,0,3}, {0,0,0,3}}, {"C7", {0,0,0,1}, {0,0,0,1}},
  {"D",  {2,2,2,0}, {1,2,3,0}}, {"Dm", {2,2,1,0}, {2,3,1,0}},
  {"Em", {0,4,3,2}, {0,3,2,1}}, {"E7", {1,2,0,2}, {1,2,0,3}},
  {"F",  {2,0,1,0}, {2,0,1,0}}, {"G",  {0,2,3,2}, {0,1,3,2}},
  {"G7", {0,2,1,2}, {0,2,1,3}}, {"A",  {2,1,0,0}, {2,1,0,0}},
  {"Am", {2,0,0,0}, {2,0,0,0}}, {"A7", {0,1,0,0}, {0,1,0,0}}
};
// One fret per course, low to high. The same fingering sounds a perfect
// fifth lower on the mandola. Repeated finger numbers indicate a barre.
inline constexpr auto courseShapes(int instrument) {
  struct Voicing {
    const char* mandolin;
    const char* mandola;
    std::array<int, 6> frets, fingers;
  };
  constexpr Voicing voicings[] = {
    {"G",   "C",   {0,0,2,3}, {0,0,1,2}},
    {"Gm",  "Cm",  {0,0,1,3}, {0,0,1,2}},
    {"G7",  "C7",  {0,0,2,1}, {0,0,2,1}},
    {"A",   "D",   {2,2,4,0}, {1,1,2,0}},
    {"Am",  "Dm",  {2,2,3,0}, {1,1,2,0}},
    {"A7",  "D7",  {2,5,4,0}, {1,3,2,0}},
    {"Bb",  "Eb",  {3,0,1,1}, {2,0,1,1}},
    {"B",   "E",   {4,1,2,2}, {3,1,2,2}},
    {"Bm",  "Em",  {4,0,2,2}, {2,0,1,1}},
    {"B7",  "E7",  {2,1,2,2}, {2,1,3,3}},
    {"C",   "F",   {0,2,3,0}, {0,1,2,0}},
    {"Cm",  "Fm",  {0,1,3,3}, {0,1,2,2}},
    {"C7",  "F7",  {3,2,3,3}, {2,1,3,3}},
    {"D",   "G",   {2,0,0,2}, {1,0,0,2}},
    {"Dm",  "Gm",  {2,0,0,1}, {2,0,0,1}},
    {"D7",  "G7",  {2,0,3,2}, {1,0,3,2}},
    {"Eb",  "Ab",  {3,1,1,3}, {2,1,1,3}},
    {"E",   "A",   {1,2,2,0}, {1,2,2,0}},
    {"Em",  "Am",  {0,2,2,0}, {0,1,1,0}},
    {"E7",  "A7",  {1,0,2,0}, {1,0,2,0}},
    {"F",   "Bb",  {2,3,3,1}, {2,3,3,1}},
    {"Fm",  "Bbm", {1,3,3,1}, {1,2,3,1}},
    {"F7",  "Bb7", {2,1,3,1}, {2,1,3,1}},
    {"F#m", "Bm",  {2,4,4,2}, {1,2,3,1}}
  };
  std::array<Shape, std::size(voicings)> result{};
  for (std::size_t i = 0; i < result.size(); ++i) {
    const auto& v = voicings[i];
    result[i] = {instrument == Mandola ? v.mandola : v.mandolin, v.frets, v.fingers};
  }
  return result;
}
inline constexpr auto mandolinShapes = courseShapes(Mandolin);
inline constexpr auto mandolaShapes = courseShapes(Mandola);

inline constexpr std::span<const Shape> chordLibrary(const Tuning& t) {
  if (t.instrument == Guitar && t.strings == 6 && t.midi == tunings[defaultTuning(Guitar)].midi)
    return shapes;
  if (t.strings != 4) return {};
  if (t.instrument == Ukulele && (t.midi[0] == 55 || t.midi[0] == 67) &&
      t.midi[1] == 60 && t.midi[2] == 64 && t.midi[3] == 69)
    return ukuleleShapes;
  if (isCourseInstrument(t.instrument) && t.midi == tunings[defaultTuning(t.instrument)].midi) {
    if (t.instrument == Mandolin) return mandolinShapes;
    return mandolaShapes;
  }
  return {};
}
inline constexpr bool hasChordLibrary(const Tuning& t) {
  return !chordLibrary(t).empty();
}
inline constexpr const char* pitchNames[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
inline double frequency(int midi, double a4 = 440) { return a4 * std::pow(2.0, (midi - 69) / 12.0); }
inline std::string note(int midi) {
  if (midi < 0 || midi > 127) return "--";
  return std::string(pitchNames[midi % 12]) + std::to_string(midi / 12 - 1);
}
inline double cents(double hz, double target) {
  if (!std::isfinite(hz) || !std::isfinite(target) || hz <= 0 || target <= 0)
    return std::numeric_limits<double>::quiet_NaN();
  return 1200 * std::log2(hz / target);
}
struct Reading {
  bool valid = false;
  int midi = -1, string = -1, targetMidi = -1;
  double rawHz = 0, hz = 0, targetHz = 0, deviation = 0, harmonic = 1;
};
inline Reading read(double hz, bool voiced, int tuning, int selectedString,
                    double a4, bool assist, int semitones = 0) {
  Reading r;
  if (!voiced || !std::isfinite(hz) || hz <= 0 || !std::isfinite(a4) || a4 < 430 || a4 > 450)
    return r;
  const double midi = 69 + 12 * std::log2(hz / a4);
  if (!std::isfinite(midi) || midi < 0 || midi > 127) return r;
  r.valid = true; r.rawHz = r.hz = hz; r.midi = static_cast<int>(std::lround(midi));
  if (tuning >= 0 && tuning < static_cast<int>(std::size(tunings))) {
    const auto& t = tunings[tuning];
    const bool locked = selectedString >= 0 && selectedString < t.strings;
    if (locked) r.string = selectedString;
    else {
      double best = std::numeric_limits<double>::infinity();
      for (int i = 0; i < t.strings; ++i) {
        const double distance = std::abs(cents(hz, frequency(t.midi[i], a4)));
        if (distance < best) { best = distance; r.string = i; }
      }
    }
    r.targetMidi = t.midi[r.string] + (locked ? std::clamp(semitones, 0, 12) : 0);
    r.targetHz = frequency(r.targetMidi, a4);
    if (assist && locked) {
      double best = std::abs(cents(hz, r.targetHz));
      for (double ratio : {2.0, 3.0, 4.0, 0.5}) {
        const double distance = std::abs(cents(hz / ratio, r.targetHz));
        if (distance < best && distance <= 45) { best = distance; r.hz = hz / ratio; r.harmonic = ratio; }
      }
    }
  } else {
    r.targetMidi = r.midi;
    r.targetHz = frequency(r.midi, a4);
  }
  r.deviation = cents(r.hz, r.targetHz);
  return r;
}
inline const char* verdict(const Reading& r, double tolerance) {
  if (!r.valid || !std::isfinite(r.deviation)) return "Waiting for a clear note";
  if (std::abs(r.deviation) <= std::clamp(tolerance, 1.0, 5.0)) return "In tune";
  return r.deviation < 0 ? "Flat - raise the pitch" : "Sharp - lower the pitch";
}
inline int firstFret(const Shape& s) {
  int low = 25, high = 0;
  for (int fret : s.frets) if (fret > 0) { low = std::min(low, fret); high = std::max(high, fret); }
  return high <= 5 ? 1 : low;
}
inline std::vector<int> shapePitches(const Shape& s, const Tuning& tuning) {
  std::vector<int> pitches;
  for (int i = 0; i < tuning.strings; ++i)
    if (s.frets[i] >= 0) pitches.push_back(tuning.midi[i] + s.frets[i]);
  return pitches;
}
inline std::string shapeNotes(const Shape& s, const Tuning& tuning = tunings[0]) {
  std::string result;
  for (int midi : shapePitches(s, tuning)) {
    if (!result.empty()) result += "  ";
    result += note(midi);
  }
  return result;
}
// Convert a triad state to an authored voicing, accepting enharmonic spellings.
inline const Shape* shapeForState(int state) {
  if (state < 0 || state >= 24) return nullptr;
  const std::string desired = std::string(pitchNames[state % 12]) + (state >= 12 ? "m" : "");
  static constexpr const char* flat[] = {"C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B"};
  const std::string alternate = std::string(flat[state % 12]) + (state >= 12 ? "m" : "");
  for (const auto& s : shapes) if (s.name == desired || s.name == alternate) return &s;
  return nullptr;
}
}
