#pragma once

#include <chrono>
#include <filesystem>
#include <string>

namespace app {

// Compare existing files by identity (including hard links). For new files
// resolve the containing directory, including any symlinks in the path.
inline bool sameFile(const std::filesystem::path& a, const std::filesystem::path& b) {
  namespace fs = std::filesystem;
  if (a.empty() || b.empty()) return false;
  std::error_code ec;
  if (fs::equivalent(a, b, ec)) return true;
  const auto resolve = [](const fs::path& p) {
    std::error_code error;
    const auto absolute = fs::absolute(p, error);
    if (error) return p.lexically_normal();
    auto resolved = fs::weakly_canonical(absolute, error);
    return error ? absolute.lexically_normal() : resolved;
  };
  const auto left = resolve(a), right = resolve(b);
#ifdef _WIN32
  return _wcsicmp(left.c_str(), right.c_str()) == 0;
#else
  return left == right;
#endif
}

// Keep the previous file intact until the writer has successfully closed.
// Reserving a directory next to the destination gives concurrent exports
// distinct paths on the same filesystem, so publish is a single rename.
class ExportFile {
  std::filesystem::path destination_, directory_, staged_;

 public:
  ExportFile() = default;
  ExportFile(const ExportFile&) = delete;
  ExportFile& operator=(const ExportFile&) = delete;

  ~ExportFile() {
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
      destination_ = destination;
      staged_ = directory_ / "output";
      return true;
    }
    return false;
  }

  std::string path() const { return staged_.string(); }

  bool publish() {
    namespace fs = std::filesystem;
    if (staged_.empty()) return false;
    std::error_code ec;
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

}  // namespace app
