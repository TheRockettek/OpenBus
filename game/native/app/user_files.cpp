#include "user_files.hpp"

#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace openbus::app {
namespace {
fs::path base_folder(bool config) {
  auto base = platform::user_base(config);
  return base.empty() ? base : base / "omsi-native";
}
} // namespace
FolderLock::FolderLock(const fs::path &file)
    : lock(fs::absolute(file).parent_path()) {}

fs::path default_config_file(std::string_view filename) {
  auto base = base_folder(true);
  return base.empty() ? fs::path{} : base / filename;
}
fs::path user_folder(const Content &content, bool config, bool create) {
  const auto base = base_folder(config);
  if (base.empty())
    throw std::runtime_error(
        config ? "set XDG_CONFIG_HOME or specify a controls file"
               : "set XDG_STATE_HOME or supply --save FILE");
  const auto folder = fs::weakly_canonical(base);
  const auto &root = content.root();
  if (platform::within(root, folder))
    throw std::runtime_error(
        "user files cannot be placed inside the content tree");
  if (create)
    fs::create_directories(folder);
  return folder;
}

fs::path photo_folder(const Content &content) {
  const auto folder = user_folder(content, false, true) / "photos";
  if (fs::is_symlink(folder))
    throw std::runtime_error("The photos folder cannot be a symbolic link");
  fs::create_directory(folder);
  return folder;
}

void write_user_file(const Content &content, const fs::path &destination,
                     std::string_view bytes,
                     bool (*accept_header)(std::string_view)) {
  verify_output(content, destination);
  platform::write_atomic(destination, bytes, true, [&] {
    verify_output(content, destination);
    if (!fs::exists(destination) || !fs::file_size(destination))
      return;
    std::ifstream existing(destination);
    char header[512]{};
    existing.getline(header, sizeof header);
    std::string_view first(header);
    if (first.ends_with('\r'))
      first.remove_suffix(1);
    if (!existing || !accept_header(first))
      throw std::invalid_argument("refusing to replace an unrelated file: " +
                                  destination.string());
  });
}
} // namespace openbus::app
