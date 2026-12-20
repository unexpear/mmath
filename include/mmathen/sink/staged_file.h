#pragma once

#include <chrono>
#include <filesystem>
#include <string>

namespace mmathen {

// Keep the previous file intact until the writer has successfully closed.
// Reserving a directory next to the destination gives concurrent exports
// distinct paths on the same filesystem, so publish is a single rename.
class StagedFile {
  std::filesystem::path destination_, directory_, staged_;

 public:
  StagedFile() = default;
  StagedFile(const StagedFile&) = delete;
  StagedFile& operator=(const StagedFile&) = delete;

  ~StagedFile() {
    std::error_code ec;
    if (!staged_.empty()) std::filesystem::remove(staged_, ec);
    if (!directory_.empty()) std::filesystem::remove(directory_, ec);
  }

  bool prepare(const std::filesystem::path& destination) {
    namespace fs = std::filesystem;
    if (destination.filename().empty() || !directory_.empty()) return false;
    std::error_code ec;
    const auto status = fs::symlink_status(destination, ec);
    if (status.type() != fs::file_type::not_found && !fs::is_regular_file(status)) return false;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    for (int attempt = 0; attempt < 16; ++attempt) {
      const auto dir = destination.parent_path() /
          (".mmathen-" + std::to_string(stamp) + "-" + std::to_string(attempt));
      if (!fs::create_directory(dir, ec)) {
        if (ec) return false;
        continue;
      }
      directory_ = dir;
#ifndef _WIN32
      fs::permissions(directory_, fs::perms::owner_all, ec);
      if (ec) return false;
#endif
      destination_ = destination;
      staged_ = directory_ / "output";
      return true;
    }
    return false;
  }

  const std::filesystem::path& nativePath() const { return staged_; }
  std::string path() const { return staged_.string(); }

  bool publish(bool replace = true) {
    namespace fs = std::filesystem;
    if (staged_.empty()) return false;
    std::error_code ec;
    if (!replace) {
      // Publish a new file without a check-then-rename race. The destructor
      // removes our staging link after the caller sees a successful publish.
      fs::create_hard_link(staged_, destination_, ec);
      return !ec;
    }
    const auto current = fs::symlink_status(destination_, ec);
    if (current.type() != fs::file_type::not_found) {
      if (!fs::is_regular_file(current)) return false;
      const auto writable = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
      if ((current.permissions() & writable) == fs::perms::none) return false;
      fs::permissions(staged_, current.permissions() & fs::perms::all, ec);
      if (ec) return false;
    }
    fs::rename(staged_, destination_, ec);
    if (ec) return false;
    staged_.clear();
    return true;
  }
};

}  // namespace mmathen
