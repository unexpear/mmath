#include <catch2/catch_test_macros.hpp>

#include "../app/eq_settings.h"

TEST_CASE("Graphic EQ preset follows the actual band gains", "[desktop][eq]") {
  app::EqSettings eq;
  REQUIRE(eq.graphicPreset() == 0);
  for (std::size_t i = 0; i < app::kGraphicPresets.size(); ++i) {
    eq.gains = app::kGraphicPresets[i];
    REQUIRE(eq.graphicPreset() == static_cast<int>(i));
    eq.gains[2] += 0.5f;
    REQUIRE(eq.graphicPreset() == -1);
    eq.gains[2] -= 0.5f;
    REQUIRE(eq.graphicPreset() == static_cast<int>(i));
  }
}

TEST_CASE("EQ A and B retain independent manual setups across modes", "[desktop][eq]") {
  app::EqSettings eq;
  app::EqComparison comparison;
  eq.gains = app::kGraphicPresets[2];
  eq.graphicSolver = 1;
  eq.target = 2;
  eq.volumeDb = -3.0f;
  REQUIRE_FALSE(comparison.editingB());
  REQUIRE(comparison.select(eq, true));
  REQUIRE(comparison.editingB());
  REQUIRE(eq.graphicPreset() == 2);
  REQUIRE(eq.target == 2);

  eq.mode = app::EqMode::Parametric;
  eq.pbands[3] = {true, app::PType::HighCut, 9500.0f, 0.0f, 0.7f, 3};
  eq.volumeDb = -6.0f;
  eq.target = 1;
  eq.autoHeadroom = false;
  eq.on = false;
  eq.gains[0] = -1.0f;
  eq.graphicSolver = 0;
  REQUIRE_FALSE(comparison.select(eq, true));
  REQUIRE(comparison.select(eq, false));
  REQUIRE(eq.mode == app::EqMode::Graphic);
  REQUIRE(eq.graphicPreset() == 2);
  REQUIRE(eq.graphicSolver == 1);
  REQUIRE(eq.target == 2);
  REQUIRE(eq.volumeDb == -3.0f);
  REQUIRE(eq.autoHeadroom);
  REQUIRE(eq.on);
  REQUIRE_FALSE(eq.pbands[3].on);

  REQUIRE(comparison.select(eq, true));
  REQUIRE(eq.mode == app::EqMode::Parametric);
  REQUIRE(eq.pbands[3].slope == 3);
  REQUIRE(eq.pbands[3].freq == 9500.0f);
  REQUIRE(eq.target == 1);
  REQUIRE(eq.volumeDb == -6.0f);
  REQUIRE_FALSE(eq.autoHeadroom);
  REQUIRE_FALSE(eq.on);
  REQUIRE(eq.graphicPreset() == -1);
}

TEST_CASE("Copy replaces only the other EQ setup and excludes Match", "[desktop][eq]") {
  app::EqSettings eq;
  app::EqComparison comparison;
  eq.gains[2] = 5.0f;
  comparison.copyToOther(eq);
  eq.gains[2] = 2.0f;
  REQUIRE(comparison.select(eq, true));
  REQUIRE(eq.gains[2] == 5.0f);

  eq.gains[2] = 1.0f;
  comparison.copyToOther(eq);
  REQUIRE(comparison.editingB());
  eq.mode = app::EqMode::Match;
  eq.gains[2] = 4.0f;
  comparison.copyToOther(eq);
  REQUIRE_FALSE(comparison.select(eq, false));
  REQUIRE(comparison.editingB());
  eq.mode = app::EqMode::Parametric;
  REQUIRE(comparison.select(eq, false));
  REQUIRE(eq.mode == app::EqMode::Graphic);
  REQUIRE(eq.gains[2] == 1.0f);
}
