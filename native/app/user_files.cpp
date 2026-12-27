#include "user_files.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <stdexcept>
#include <sys/file.h>
#include <system_error>
#include <unistd.h>

namespace openbus::app {
namespace {
fs::path base_folder(bool config) {
  fs::path base;
  if (auto *p = std::getenv(config ? "XDG_CONFIG_HOME" : "XDG_STATE_HOME");
      p && fs::path(p).is_absolute())
    base = p;
  if (base.empty())
    if (auto *p = std::getenv("HOME"); p && fs::path(p).is_absolute())
      base = fs::path(p) / (config ? ".config" : ".local/state");
  if (base.empty())
    return {};
  return base / "omsi-native";
}
} // namespace
FolderLock::FolderLock(const fs::path &file) {
  fd = ::open(fs::absolute(file).parent_path().c_str(),
              O_DIRECTORY | O_RDONLY | O_CLOEXEC);
  if (fd < 0)
    throw std::system_error(errno, std::generic_category(),
                            "opening output directory");
  while (::flock(fd, LOCK_EX) < 0) {
    if (errno == EINTR)
      continue;
    const auto code = errno;
    ::close(fd);
    throw std::system_error(code, std::generic_category(),
                            "locking output directory");
  }
}
FolderLock::~FolderLock() { ::close(fd); }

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
  if (std::mismatch(root.begin(), root.end(), folder.begin(), folder.end())
          .first == root.end())
    throw std::runtime_error(
        "user files cannot be placed inside the content tree");
  if (create)
    fs::create_directories(folder);
  return folder;
}

void write_user_file(const Content &content, const fs::path &destination,
                     std::string_view bytes,
                     bool (*accept_header)(std::string_view)) {
  verify_output(content, destination);
  if (fs::exists(destination) && fs::file_size(destination)) {
    std::ifstream existing(destination);
    char header[512]{};
    existing.getline(header, sizeof header);
    std::string_view first(header);
    if (first.ends_with('\r'))
      first.remove_suffix(1);
    if (!existing || !accept_header(first))
      throw std::invalid_argument("refusing to replace an unrelated file: " +
                                  destination.string());
  }
  auto path = destination.string() + ".tmp.XXXXXX";
  int fd = mkstemp(path.data());
  if (fd < 0)
    throw std::system_error(errno, std::generic_category(),
                            "opening temporary save");
  try {
    std::size_t offset = 0;
    while (offset < bytes.size()) {
      const auto n = ::write(fd, bytes.data() + offset, bytes.size() - offset);
      if (n < 0 && errno == EINTR)
        continue;
      if (n <= 0)
        throw std::system_error(errno, std::generic_category(), "writing save");
      offset += static_cast<std::size_t>(n);
    }
    if (::fsync(fd) < 0)
      throw std::system_error(errno, std::generic_category(), "flushing save");
    const auto result = ::close(fd);
    fd = -1;
    if (result < 0)
      throw std::system_error(errno, std::generic_category(), "closing save");
    verify_output(content, destination);
    fs::rename(path, destination);
  } catch (...) {
    if (fd >= 0)
      ::close(fd);
    std::error_code error;
    fs::remove(path, error);
    throw;
  }
}
} // namespace openbus::app
