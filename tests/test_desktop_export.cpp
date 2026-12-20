#include <catch2/catch_test_macros.hpp>

#include "../app/export_file.h"

#include <filesystem>
#include <fstream>
#include <string>

namespace {
namespace fs = std::filesystem;

std::string read(const fs::path& path) {
  std::string value;
  std::getline(std::ifstream(path), value);
  return value;
}
}  // namespace

TEST_CASE("Cancelling or failing a desktop export preserves existing audio", "[desktop][export]") {
  const auto destination = fs::path("desktop-export-rollback.wav");
  REQUIRE_FALSE(fs::exists(destination));
  std::ofstream(destination) << "original";
  fs::path temp;
  {
    app::ExportFile output;
    REQUIRE(output.prepare(destination));
    temp = output.path();
    std::ofstream(temp) << "partial";
    CHECK(read(destination) == "original");
    // An abandoned worker never publishes its result.
  }
  CHECK_FALSE(fs::exists(temp.parent_path()));
  CHECK(read(destination) == "original");
  {
    app::ExportFile output;
    REQUIRE(output.prepare(destination));
    CHECK_FALSE(output.publish());  // writer failed to create the staged file
    CHECK(read(destination) == "original");
  }
  CHECK(fs::remove(destination));
}

TEST_CASE("Independent desktop exports publish only their own closed files", "[desktop][export]") {
  const auto destination = fs::path("desktop-export-complete.wav");
  REQUIRE_FALSE(fs::exists(destination));
  app::ExportFile first, second;
  REQUIRE(first.prepare(destination));
  REQUIRE(second.prepare(destination));
  REQUIRE(first.path() != second.path());
  std::ofstream(first.path()) << "first";
  std::ofstream(second.path()) << "second";
  REQUIRE(first.publish());
  CHECK(read(destination) == "first");
  REQUIRE(second.publish());
  CHECK(read(destination) == "second");
  CHECK_FALSE(first.publish());
  CHECK(fs::remove(destination));
}

TEST_CASE("Desktop outputs cannot alias a source or one another", "[desktop][export]") {
  const fs::path root = "desktop-output-alias-test";
  REQUIRE(fs::create_directory(root));
  const auto original = root / "song.mmusic";
  const auto alias = root / "another.mmusic";
  std::ofstream(original) << "score";
  CHECK(app::sameFile(original, root / "." / original.filename()));
  CHECK(app::sameFile("new.wav", root / ".." / "new.wav"));
  CHECK_FALSE(app::sameFile("", ""));
  CHECK_FALSE(app::sameFile(original, root / "new.wav"));
  std::error_code ec;
  fs::create_hard_link(original, alias, ec);
  if (!ec) {
    CHECK(app::sameFile(original, alias));
    CHECK(fs::remove(alias));
  }
  fs::create_symlink(original.filename(), alias, ec);
  if (!ec) {
    CHECK(app::sameFile(original, alias));
    CHECK(fs::remove(alias));
  }
  CHECK(fs::remove(original));
  CHECK(fs::remove(root));
}
