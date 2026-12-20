#include <catch2/catch_test_macros.hpp>

#include "../app/model_preview.h"

#include <thread>

namespace {
using namespace app::music;
TEST_CASE("A newer preview replaces pending audio and a view switch cancels it", "[desktop][preview]") {
  ModelPreview preview;
  const Performance harp{Voice::ModelHarp};
  preview.request({60},440,48000,harp,false,false);
  REQUIRE(preview.pending());
  REQUIRE_FALSE(preview.poll(harp.voice));
  preview.request({72},440,44100,harp,false,false);
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  std::optional<mmathen::WavData> result;
  while (preview.pending() && std::chrono::steady_clock::now()<deadline) {
    result = preview.poll(harp.voice);
    if (result) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  REQUIRE(result.has_value());
  CHECK(result->rate.value()==44100);
  CHECK(result->samples==instrumentTones({72},440,44100,harp).samples);
  CHECK_FALSE(preview.pending());
  preview.request({60},440,48000,harp,false,false);
  REQUIRE_FALSE(preview.poll(harp.voice));
  CHECK_FALSE(preview.poll(Voice::Piano));
  CHECK_FALSE(preview.pending());
  preview.request({60},440,48000,harp,false,false);
  preview.cancel();
  CHECK_FALSE(preview.poll(harp.voice));
  CHECK_FALSE(preview.pending());
}
}
