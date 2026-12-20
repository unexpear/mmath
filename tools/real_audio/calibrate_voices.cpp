/* Offline probe for calibrate_voices.py. Build after the mmathen_voices target.
c++ -std=c++20 -O2 -fno-fast-math -ffp-contract=off tools/real_audio/calibrate_voices.cpp \
    -Iinclude build/libmmathen_voices.a -pthread -o build/calibrate_voices
*/
#include "../../app/arrangement.h"

#include <cstdio>
#include <iostream>
#include <iterator>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

using namespace app::music;

struct Pair {
  const char* key;
  Voice recording;
  int low, high;
};

// Restrict decisions to the registers actually tested. Outside these ranges,
// a sampler stretching a single root is a poor reference for the other engine.
constexpr Pair pairs[] = {
    {"Violin", Voice::Violin, 55, 84},
    {"Viola", Voice::Viola, 48, 75},
    {"Cello", Voice::Cello, 36, 67},
    {"DoubleBass", Voice::DoubleBass, 28, 52},
    {"Nylon", Voice::Nylon, 40, 76},
    {"PizzBass", Voice::PizzBass, 28, 52},
    {"Harp", Voice::Harp, 36, 84},
    {"Piano", Voice::Piano, 30, 90},
    {"Glockenspiel", Voice::Glockenspiel, 72, 96},
    {"Chimes", Voice::Chimes, 48, 78},
    {"Flute", Voice::Flute, 60, 90},
    {"Clarinet", Voice::Clarinet, 50, 84},
    {"Trumpet", Voice::Trumpet, 54, 81},
    {"Trombone", Voice::Trombone, 40, 69},
};

static_assert(std::size(pairs) == std::size(voicePairs));

int main() {
#ifdef _WIN32
  if (_setmode(_fileno(stdout), _O_BINARY) == -1) return 1;
#endif
  // A single stereo score puts the explicit recording on the left and the
  // explicit model on the right, with the arranger's timing and equal gain.
  const std::atomic<bool> cancel{false};
  Arrangement score;
  score.bpm = 80;
  score.bars = 1;
  score.parts.resize(2);
  score.parts[0].pan = -100;
  score.parts[1].pan = 100;
  for (auto& part : score.parts) part.automatic = false;
  std::cout << std::size(pairs) << '\n';
  for (const auto& pair : pairs) {
    const auto* voices = voicePair(pair.recording);
    if (!voices || voices->recording != pair.recording) return 1;
    score.parts[0].voice = pair.recording;
    score.parts[1].voice = voices->model;
    std::cout << pair.key << ' ' << pair.low << ' ' << pair.high << '\n';
    for (int midi = pair.low; midi <= pair.high; ++midi) {
      for (auto& part : score.parts) part.beats[0] = {midi, -1, 4, 75, Natural};
      const auto mix = renderArrangement(score, 440, 48000, cancel);
      if (mix.frames != 144000 || mix.channels != 2) {
        std::cerr << "Could not render " << pair.key << ' ' << midi << '\n';
        return 1;
      }
      std::cout.write(reinterpret_cast<const char*>(mix.samples.data()),
                      static_cast<std::streamsize>(mix.samples.size() * sizeof(double)));
      if (!std::cout) return 1;
    }
  }
}
