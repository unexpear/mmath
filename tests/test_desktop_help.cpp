#include <catch2/catch_test_macros.hpp>
#include "../app/help_topics.h"

namespace {
using namespace app::help;

TEST_CASE("Help search recognizes workflow terms in any order and case", "[desktop][help]") {
  const auto first=[](std::string_view query) {
    const Results r(query);
    REQUIRE(r.count>0);
    return r.ids[0];
  };
  CHECK(first("  tReMoLo  ")==Notes);
  CHECK(first("entry STEP")==Notes);
  CHECK(first("portamento")==Notes);
  CHECK(first("grace down")==Notes);
  CHECK(first("shape the middle")==Passages);
  CHECK(first("bass clarinet")==Instruments);
  CHECK(first("bars loop")==Passages);
  CHECK(first("transpose semitones")==Passages);
  CHECK(first("crescendo")==Passages);
  CHECK(first("small ensembles")==Instruments);
  CHECK(first("flute harp")==Instruments);
  CHECK(first("rolled chord")==Notes);
  CHECK(first("swell")==Notes);
  CHECK(first("set style")==Passages);
  CHECK(first("shape tempo")==Passages);
  CHECK(first("ritardando")==Passages);
  CHECK(first("let ring")==Notes);
  CHECK(first("marcato")==Notes);
  CHECK(first("spiccato")==Notes);
  CHECK(first("vibrato tenuto")==Notes);
  CHECK(first("swing triplet")==Orchestra);
  CHECK(first("violin duo")==Instruments);
  CHECK(first("horn choir")==Instruments);
  CHECK(first("muted trumpet")==Instruments);
  CHECK(first("no sound")==Sound);
  CHECK(first("physical model")==Builder);
  CHECK(first("auto source")==Builder);
  CHECK(first("drum kit")==Builder);
  CHECK(first("shortcuts")==Keys);
  CHECK(first("EQ parametric")==Equalizer);
  CHECK(first("export A-B")==Export);
  CHECK(first("mic guitar")==Tuning);
  CHECK(first("blank tracks")==Orchestra);
  CHECK(first("noise reduction")==Repair);
  CHECK(first("arrow")==Keys);
  CHECK(Results("missing_result_404").count==0);
  CHECK(Results("mandolin limiter").count==0);
}

TEST_CASE("Clearing search restores every help topic and its instructions", "[desktop][help]") {
  const Results all("  \t ");
  REQUIRE(all.count==Count);
  for (int i=0;i<Count;++i) {
    CHECK(all.ids[i]==i);
    const Results exact(topics[i].title);
    REQUIRE(exact.count>0);
    CHECK(exact.ids[0]==i);
    for (const auto* step:topics[i].steps) CHECK((step && *step));
  }
}
}  // namespace
