#pragma once
#include "instrument_voice.h"
#include <memory>

namespace app::music {
// Immutable body rendered by a Player Builder instrument at 48 kHz. The
// playback path can retune it to the requested note and A4 just like PCM.
struct ModelRoot {
  int midi;
  double peak = 0; // original units, before gain matching
  double dampSeconds = 0; // plucked player's release at the written note end
  std::vector<double> samples;
};

// Upper bound at concert pitch, without rendering a player on the UI thread.
double modelDurationLimit(Voice voice, int midi, bool longDecay=true, double skipped=0.);
std::shared_ptr<const ModelRoot> modelRoot(Voice voice, int midi, const PlayerSettings& player,
                                           bool longDecay = false);
}  // namespace app::music
