#include <catch2/catch_test_macros.hpp>
#include "../app/player_audition.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace {
using namespace mmathen;
namespace au = app::audition;
using I = PlayerInstrument;

std::vector<double> hit(const PlayerRig& player, int note) {
  std::vector<double> mix(24000);
  const PartNote n{0.0, 0.2, note, 94.0};
  REQUIRE(au::detail::renderKit(player, {n}, mix, nullptr, nullptr));
  REQUIRE(std::all_of(mix.begin(), mix.end(), [](double x) { return std::isfinite(x); }));
  REQUIRE(au::rmsOf(mix) > 1.e-6);
  return mix;
}
}  // namespace

TEST_CASE("Interactive drums cover the keyboard, GM hits and cymbal decay", "[player_builder][percussion]") {
  const auto kit = builtInPlayer(I::DrumKit);
  constexpr int pieces[] = {36, 38, 42, 43, 45, 46, 48, 49};
  for (int midi = 21; midi <= 108; ++midi) {
    const int key = au::percussion::kitKey(midi);
    REQUIRE(std::find(std::begin(pieces), std::end(pieces), key) != std::end(pieces));
  }
  for (int key : {36, 38, 43, 45, 48}) {
    INFO(key);
    REQUIRE(au::percussion::kitKey(key) == key);
    hit(kit, key);
  }
  CHECK(hit(kit, 60) == hit(kit, 36));
  CHECK(hit(kit, 62) == hit(kit, 38));
  const auto closed = hit(kit, 42), open = hit(kit, 46);
  CHECK(std::all_of(closed.begin() + 9600, closed.end(), [](double x) { return x == 0.0; }));
  CHECK(std::any_of(open.begin() + 9600, open.end(), [](double x) { return std::abs(x) > 0.001; }));
  auto soft = kit;
  soft.kit.crashStickSpeedAt127 *= 0.5;
  CHECK(au::rmsOf(hit(kit, 49)) > 1.5 * au::rmsOf(hit(soft, 49)));
  CHECK(hit(kit, 49) == hit(kit, 71));
}

TEST_CASE("Percussion respects gesture, timing, cancellation and repeatability", "[player_builder][percussion]") {
  auto snare = builtInPlayer(I::SnareDrum);
  const auto first = au::renderAudition(snare, au::Phrase::Short);
  REQUIRE(first.ok);
  CHECK(first.mono == au::renderAudition(snare, au::Phrase::Short).mono);
  snare.extras.stickSpeedAt127 *= 0.5;
  const auto soft = au::renderAudition(snare, au::Phrase::Short);
  REQUIRE(soft.ok);
  CHECK(au::rmsOf(first.mono) > 1.5 * au::rmsOf(soft.mono));
  auto kit = builtInPlayer(I::DrumKit);
  kit.kit.limbOffsetSec[1] = 0.03;
  const auto late = hit(kit, 38);
  CHECK(std::all_of(late.begin(), late.begin() + 1400, [](double x) { return x == 0.0; }));
  std::atomic<bool> cancelled{true};
  CHECK_FALSE(au::renderAudition(kit, au::Phrase::Short, &cancelled).ok);
  const auto bells = builtInPlayer(I::SleighBells);
  std::vector<double> out(9600);
  const PartNote n{0., 0.1, 60, 90.};
  CHECK_FALSE(au::detail::renderSleighNote(bells, n, out, &cancelled));
  REQUIRE(au::detail::renderSleighNote(bells, n, out));
  CHECK(au::rmsOf(out) > 1.e-7);
}

TEST_CASE("Prepared modal transitions preserve the analytic damped response", "[percussion][oscillator]") {
  constexpr double omega = 3000.0, sigma = 6.0, dt = 1.0 / 192000.0;
  const FixedOscillatorStep step(omega, sigma, dt);
  OscillatorState state{0., 1.};
  for (int i = 0; i < 4096; ++i) {
    const auto next = step.advance(state, 0.);
    REQUIRE(next.ok());
    state = next.value();
  }
  const double wd = std::sqrt(omega * omega - sigma * sigma);
  const double t = dt * 4096.0;
  CHECK(std::abs(state.displacement - std::exp(-sigma * t) * std::sin(wd * t) / wd) < 1.e-12);
  CHECK(FixedOscillatorStep().advance({}, 0.).error() == QuantityError::InvalidArgument);
  CHECK(FixedOscillatorStep(omega, omega, dt).advance({}, 0.).error() == QuantityError::DomainError);
}

TEST_CASE("Kit membrane and cymbal setup can run concurrently", "[player_builder][percussion]") {
  // On a fresh process this exercises concurrent Bessel series evaluations
  // in the membrane and plate models. TSan also checks shared libm state.
  const auto kit = builtInPlayer(I::DrumKit);
  const auto first = au::renderAudition(kit, au::Phrase::Short);
  const auto second = au::renderAudition(kit, au::Phrase::Short);
  REQUIRE(first.ok);
  REQUIRE(second.ok);
  CHECK(au::peakOf(first.mono) > 1.e-6);
  CHECK(first.mono == second.mono);
}
