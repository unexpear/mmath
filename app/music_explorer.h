#pragma once
#include <array>
#include <limits>
#include <numbers>
#include <string>
#include <utility>
#include <vector>
#include <mmathen/sink/wav_reader.h>
#include "tuner_controls.h"

namespace app::music {
struct Quality { const char* name; std::array<int,4> steps; int count; };
inline constexpr Quality qualities[] = {
  {"Major", {0,4,7,0}, 3}, {"Minor", {0,3,7,0}, 3},
  {"Dominant 7", {0,4,7,10}, 4}, {"Major 7", {0,4,7,11}, 4},
  {"Minor 7", {0,3,7,10}, 4}, {"Diminished", {0,3,6,0}, 3},
  {"Suspended 2", {0,2,7,0}, 3}, {"Suspended 4", {0,5,7,0}, 3}
};
inline bool blackKey(int midi) {
  const int pc=midi%12;
  return pc==1 || pc==3 || pc==6 || pc==8 || pc==10;
}
// Root/quality are chosen by the user for study, never fed to recognition.
inline std::vector<int> voicing(int root, int quality, int inversion) {
  if(root<21 || root>108 || quality<0 || quality>=static_cast<int>(std::size(qualities))) return {};
  const auto& q=qualities[quality];
  if(inversion<0 || inversion>=q.count) return {};
  std::vector<int> notes;
  for(int i=0;i<q.count;++i) {
    const int midi=root+q.steps[static_cast<std::size_t>(i)]+(i<inversion?12:0);
    if(midi>108) return {};
    notes.push_back(midi);
  }
  std::sort(notes.begin(),notes.end());
  return notes;
}

// The detail keyboard spans two octaves. Keep its usual octave boundary
// until an inversion needs more room above the root. Both ends must be
// white keys so the black keys sit fully inside the keyboard.
inline int detailKeyboardStart(int root, const std::vector<int>& notes) {
  int low=std::clamp(root/12*12,21,84);
  if(!notes.empty()) low=std::max(low,notes.back()-24);
  return blackKey(low) ? low+1 : low;
}

inline const char* interval(int steps) {
  constexpr const char* names[]{"Unison","Minor 2nd","Major 2nd","Minor 3rd","Major 3rd","Perfect 4th",
    "Tritone","Perfect 5th","Minor 6th","Major 6th","Minor 7th","Major 7th","Octave",
    "Minor 9th","Major 9th","Minor 10th","Major 10th","Perfect 11th","Augmented 11th","Perfect 12th"};
  return steps>=0 && steps<static_cast<int>(std::size(names)) ? names[steps] : "Compound interval";
}

struct Scale { const char* name; std::array<int,8> steps; int count; };
inline constexpr Scale scales[] = {
  {"Major",            {0,2,4,5,7,9,11,12}, 8},
  {"Natural minor",    {0,2,3,5,7,8,10,12}, 8},
  {"Harmonic minor",   {0,2,3,5,7,8,11,12}, 8},
  {"Major pentatonic", {0,2,4,7,9,12},      6},
  {"Minor pentatonic", {0,3,5,7,10,12},     6},
  {"Minor blues",      {0,3,5,6,7,10,12},   7},
  {"Dorian",           {0,2,3,5,7,9,10,12}, 8},
  {"Mixolydian",       {0,2,4,5,7,9,10,12}, 8}
};
struct ScaleNote {
  int midi;
  const char* degree;
  std::string name;
};

inline std::vector<ScaleNote> practiceScale(int root, int index) {
  if (root < 21 || root > 108 || index < 0 || index >= static_cast<int>(std::size(scales))) return {};
  if (root > 96) root -= 12;  // Keep the whole octave playable without changing the chord.
  const auto& scale = scales[index];
  // Keep the letter of each scale degree, including the blues scale's flat fifth.
  // Among enharmonic roots, prefer the spelling with fewer accidentals.
  constexpr int natural[] = {0,2,4,5,7,9,11};
  constexpr int letters[] = {0,1,1,2,2,3,4,4,5,5,6,6,7};
  constexpr const char* degrees[] = {"1","b2","2","b3","3","4","b5","5","b6","6","b7","7","8"};
  const auto accidental = [&](int tonic, int step) {
    const int pitch = natural[(tonic + letters[step]) % 7];
    return (root + step - pitch + 6) % 12 - 6;
  };
  int tonic = 0, best = std::numeric_limits<int>::max();
  for (int letter = 0; letter < 7; ++letter) {
    int cost = 0;
    for (int i = 0; i < scale.count - 1; ++i) {
      const int shift = std::abs(accidental(letter,scale.steps[i]));
      cost += shift > 1 ? 10 * shift : shift;
    }
    if (cost < best) { tonic = letter; best = cost; }
  }
  std::vector<ScaleNote> notes;
  for (int i = 0; i < scale.count; ++i) {
    const int step = scale.steps[i], midi = root + step;
    const int shift = accidental(tonic,step);
    std::string name(1, "CDEFGAB"[(tonic + letters[step]) % 7]);
    name.append(std::abs(shift), shift < 0 ? 'b' : '#');
    name += std::to_string((midi - shift) / 12 - 1);
    notes.push_back({midi, degrees[step], std::move(name)});
  }
  return notes;
}
inline std::vector<int> scaleSequence(const std::vector<ScaleNote>& notes, bool descending) {
  std::vector<int> sequence;
  for (const auto& note : notes) sequence.push_back(note.midi);
  if (descending) std::reverse(sequence.begin(), sequence.end());
  return sequence;
}

// A frequency reference free of the pitch variation in acoustic recordings.
inline mmathen::WavData referenceTones(const std::vector<int>& notes, double a4=440, int sampleRate=48000,
                                      bool arpeggiate=false, int stepMs=400) {
  mmathen::WavData w;
  std::array<double,8> omega{};
  if(notes.empty() || notes.size() > (arpeggiate ? omega.size() : 6)) return w;
  if(stepMs<150 || stepMs>900 || !std::isfinite(a4) || a4<430 || a4>450 ||
     sampleRate<8000 || sampleRate>384000) return w;
  const double rate=sampleRate;
  for(std::size_t k=0;k<notes.size();++k) {
    if(notes[k]<21 || notes[k]>108) return w;
    const double hz=tuner::frequency(notes[k],a4);
    if(hz>=rate/2) return w;  // Avoid aliasing high notes on low-rate streams.
    omega[k]=2*std::numbers::pi*hz;
  }
  w.rate=mmathen::SampleRateHz{rate}; w.channels=1; w.bitsPerSample=32; w.isFloat=true;
  // Follow the supplied order, including repeated pitches from guitar strings.
  // Each step restarts at zero with its own attack and release.
  const std::size_t steps=arpeggiate ? notes.size() : 1;
  const std::size_t voices=arpeggiate ? 1 : notes.size();
  const auto framesPerStep=static_cast<std::size_t>(std::lround(rate*(arpeggiate ? stepMs/1000.0 : 2.0)));
  const double duration=static_cast<double>(framesPerStep-1)/rate;
  const double release=arpeggiate ? .06 : .2;
  w.frames=steps*framesPerStep;
  w.samples.resize(w.frames);
  for(std::size_t step=0;step<steps;++step) {
    for(std::size_t i=0;i<framesPerStep;++i) {
      const double t=static_cast<double>(i)/rate;
      const double envelope=std::clamp(std::min(t/.015,(duration-t)/release),0.0,1.0);
      double value=0;
      for(std::size_t k=0;k<voices;++k) value+=std::sin(omega[step+k]*t);
      w.samples[step*framesPerStep+i]=.3*envelope*value/static_cast<double>(voices);
    }
  }
  return w;
}
}
