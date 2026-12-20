#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <utility>

namespace app {

enum class EqMode : int { Graphic = 0, Parametric = 1, Match = 2 };
enum class PType : int { Peak, LowShelf, HighShelf, LowCut, HighCut, BandPass, Notch };

struct PBand {
  bool on = false;
  PType type = PType::Peak;
  float freq = 1000.0f;
  float gain = 0.0f;
  float q = 1.0f;
  int slope = 1;  // 0..3 -> 12/24/36/48 dB/oct (Butterworth order 2/4/6/8)
};

using GraphicGains = std::array<float, 16>;
inline constexpr std::array<GraphicGains, 6> kGraphicPresets{{
    {},
    {6, 5, 3, 0, -3, -3, 0, 3, 5, 6},
    {8, 6, 4, 1, 0, 0, 0, 0, 0, 0},
    {0, 0, 0, 0, 0, 1, 3, 5, 6, 7},
    {-4, -3, -1, 0, 2, 4, 4, 2, 0, -1},
    {-12, -9, -4, 0, 0, 0, 0, 0, 0, 0},
}};

// Keep the controls for both manual modes together. The app designs the
// filters and computes headroom at the current sample rate after switching.
struct EqSettings {
  EqMode mode = EqMode::Graphic;
  bool on = true;
  bool autoHeadroom = true;
  float volumeDb = 0.0f;
  GraphicGains gains{};
  int graphicSolver = 0;  // 0 ACGE (D38), 1 solved centres (D25), 2 plain (D21)
  int target = 0;         // 0 stereo, 1 mid, 2 side (D37)
  std::array<PBand, 8> pbands{};

  int graphicPreset() const {
    for (std::size_t i = 0; i < kGraphicPresets.size(); ++i)
      if (gains == kGraphicPresets[i]) return static_cast<int>(i);
    return -1;
  }
};

class EqComparison {
 public:
  bool editingB() const { return editingB_; }

  void copyToOther(const EqSettings& active) {
    if (active.mode != EqMode::Match) other_ = active;
  }

  bool select(EqSettings& active, bool selectB) {
    if (selectB == editingB_ || active.mode == EqMode::Match) return false;
    // On the first visit B starts as a copy, so A survives the first edit.
    if (other_) std::swap(active, *other_);
    else other_ = active;
    editingB_ = selectB;
    return true;
  }

 private:
  std::optional<EqSettings> other_;
  bool editingB_ = false;
};

}  // namespace app
