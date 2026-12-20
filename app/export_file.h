#pragma once

#include <mmathen/sink/staged_file.h>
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

using ExportFile = mmathen::StagedFile;

}  // namespace app
