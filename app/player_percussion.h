#pragma once

// Reduced drum models for interactive auditions. The long-running reference
// solvers in snare_drum.h and cymbal_vk.h remain available via DrumSolver::Full.
#include <mmathen/instruments/cymbal_vk.h>
#include <mmathen/instruments/player_profile.h>
#include <mmathen/instruments/snare_drum.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <vector>

namespace app::audition {

enum class DrumSolver { Modal, Full };

namespace percussion {

// Use the seven GM kit pieces in the written patterns, plus open hats. For
// the rest of the keyboard, white keys C..B play the kit from kick to crash.
inline int kitKey(int midi) {
  switch (midi) {
    case 35: case 36: return 36;
    case 37: case 38: case 39: case 40: return 38;
    case 41: case 43: return 43;
    case 42: case 44: return 42;
    case 45: case 47: return 45;
    case 46: return 46;
    case 48: case 50: return 48;
    case 49: case 51: case 52: case 55: case 57: case 59: return 49;
    default: {
      constexpr int keys[] = {36,42,38,46,43,45,42,48,46,42,46,49};
      return keys[(midi % 12 + 12) % 12];
    }
  }
}

// Free modal response after a strike. Two states per mode, no trig or
// exponential evaluations in the sample loop.
inline void ring(std::vector<double>& out, double rate, double hz, double sigma, double level, double phase) {
  const double omega = mmathen::constants::twoPi * hz / rate;
  const double amp = std::exp(-sigma / rate);
  const double c = 2.0 * amp * std::cos(omega), r2 = amp * amp;
  double y1 = level * std::sin(phase), y2 = level * std::sin(phase - omega) / amp;
  for (auto& x : out) {
    const double y = c * y1 - r2 * y2;
    x += y;
    y2 = y1;
    y1 = y;
  }
}

// Approximate the many irregular contacts by band-limited noise matched to
// the decay of the wire buzz or plate wash. The two one-pole sections set
// the low and high corners. The strike transient decays separately.
inline void texture(std::vector<double>& out, double rate, mmathen::player_detail::Rng& rng,
                    double level, double loHz, double hiHz, double decay, double rise) {
  const double lo = 1.0 - std::exp(-mmathen::constants::twoPi * loHz / rate);
  const double hi = 1.0 - std::exp(-mmathen::constants::twoPi * hiHz / rate);
  const double tail = std::exp(-decay / rate), attack = std::exp(-1.0 / (rise * rate));
  const double stick = std::exp(-1.0 / (0.0015 * rate));
  double slow = 0.0, fast = 0.0, pulse = 1.0, onset = 1.0;
  for (auto& x : out) {
    const double excitation = 2.0 * rng.uniform() - 1.0;
    slow += lo * (excitation - slow);
    fast += hi * (excitation - fast);
    x += level * ((fast - slow) * (1.0 - onset) + 0.6 * pulse * excitation);
    pulse *= stick;
    onset *= attack;
    level *= tail;
  }
}

inline void fade(std::vector<double>& out, double rate, double seconds) {
  const auto tail = std::min(out.size(), static_cast<std::size_t>(rate * seconds));
  const auto front = std::min(out.size(), static_cast<std::size_t>(rate * 0.0005));
  for (std::size_t i = 0; i < front; ++i) out[i] *= double(i) / double(front);
  for (std::size_t i = 0; i < tail; ++i) out[out.size() - 1 - i] *= double(i) / double(tail);
}

inline void snare(std::vector<double>& out, double rate, double speed, std::size_t hit) {
  // The full 14-inch coupled head model peaks at 232..236 Hz. Keep that
  // resonance and higher membrane modes at the unloaded Bessel ratios.
  // The velocity-dependent wire envelope targets ~100 ms to -20 dB.
  using namespace mmathen;
  player_detail::Rng rng(0x51a4ec + hit);
  constexpr double coupled = 234.0;
  const double hardness = std::clamp(speed / 6.0, 0.0, 1.0);
  ring(out, rate, coupled, constants::pi * coupled / kSnareHeadQ, 1.55 * speed, 0.0);
  static const auto overtones = [] {
    std::array<double, 8> hz{};
    for (int i = 0; i < 8; ++i)
      hz[i] = kSnareBatterHz * besselJZero(1 + i % 4, 1 + i / 4).value() / besselJZero(0,1).value();
    return hz;
  }();
  for (double f : overtones)
    ring(out, rate, f, constants::pi * f / kSnareHeadQ, 0.36 * speed * (0.7 + hardness),
         constants::twoPi * rng.uniform());
  texture(out, rate, rng, 2.6 * speed, 950.0, 6300.0 + 5800.0 * hardness, 28.0 - 9.0 * hardness, 0.002);
  fade(out, rate, 0.015);
}

inline bool cymbal(std::vector<double>& out, double rate, double speed, int key,
                   std::size_t hit, const std::atomic<bool>* cancel) {
  using namespace mmathen;
  // Shared sparse free-edge modes of a B20 plate. Frequency scales as
  // thickness / radius^2. Solve once and keep the same plate across hits.
  struct Plate {
    std::vector<double> modes;
    double hatRatio;
  };
  static const auto plate = [] {
    const auto set = sabianXsrCompleteSet().value();
    const double ratio = set.crash16.radius.value() / set.hiHatTop.radius.value();
    Plate p{{}, 2.0 * ratio * ratio};  // 1 mm hat vs 0.5 mm crash
    const CymbalMaterial bronze{kCrashCymbalThicknessM, kB20YoungsModulusPa, kB20DensityKgPerM3, kB20Poisson};
    for (int n = 2; n <= 14; n += 2) {
      for (int k = 2; k <= 8; k += 2) {
        const auto f = cymbalModeFrequency(set.crash16, bronze, n, k);
        if (f.ok()) p.modes.push_back(f.value().value());
      }
    }
    return p;
  }();
  const bool crash = key == 49, open = key == 46;
  const double hardness = std::clamp(speed / (crash ? 11.0 : 6.0), 0.0, 1.0);
  player_detail::Rng rng(0x7ad742 + hit);
  for (double f : plate.modes) {
    if (cancel && cancel->load()) return false;
    if (!crash) f *= plate.hatRatio;
    if (f > 0.45 * rate) continue;
    const double loss = kCymbalLossConstantPerS + kCymbalLossCoefficient *
        std::pow(constants::twoPi * f, kCymbalLossExponent);
    const double sigma = 0.5 * kCrashCymbalLossScale * loss + (crash ? 0.0 : open ? 6.0 : 38.0);
    const double level = speed * (crash ? 0.036 : 0.22) * std::min(1.0, f / 750.0);
    ring(out, rate, f, sigma, level, constants::twoPi * rng.uniform());
  }
  // Approximate energy spreading into densely spaced high modes. Hard
  // strokes reach the upper band sooner and excite more of it.
  texture(out, rate, rng, speed * (crash ? 0.8 : 3.2), crash ? 1500.0 : 3400.0,
          5600.0 + 9500.0 * hardness, crash ? 2.6 : open ? 9.0 : 45.0,
          crash ? 0.060 - 0.055 * hardness : 0.0008);
  fade(out, rate, crash ? 0.5 : 0.02);
  return !plate.modes.empty();
}

}  // namespace percussion
}  // namespace app::audition
