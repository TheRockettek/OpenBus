#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace openbus::log {
enum class Level { Debug, Info, Warn, Error };
inline constexpr std::string_view names[]{"DEBUG", "INFO", "WARN", "ERROR"};
inline constexpr std::string_view signature = "OpenBus diagnostic log v1";

// One sink serializes complete records from the host and simulation workers.
class Sink {
  std::mutex mutex;
  std::ofstream file;
  std::atomic<Level> minimum{Level::Info};
public:
  void set_level(Level level) { minimum.store(level, std::memory_order_relaxed); }
  bool enabled(Level level) const { return level >= minimum.load(std::memory_order_relaxed); }
  void open_file(const std::filesystem::path &path) {
    std::lock_guard lock(mutex);
    if (path.empty())
      return;
    if (std::filesystem::exists(path) && std::filesystem::file_size(path)) {
      std::ifstream previous(path);
      std::string header;
      std::getline(previous, header);
      if (header != signature)
        throw std::runtime_error("refusing to append to an unrelated log file");
    }
    const bool empty = !std::filesystem::exists(path) || !std::filesystem::file_size(path);
    file.open(path, std::ios::app);
    if (!file)
      throw std::runtime_error("cannot open diagnostic log file");
    if (empty)
      file << signature << '\n';
  }
  void write(Level level, std::string_view category, std::string_view message) {
    if (!enabled(level))
      return;
    std::lock_guard lock(mutex);
    const auto timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    std::string line(message);
    std::replace(line.begin(), line.end(), '\n', ' ');
    std::replace(line.begin(), line.end(), '\r', ' ');
    std::ostringstream record;
    record << timestamp << " [" << names[static_cast<unsigned>(level)] << "] ["
           << category << "] " << line << '\n';
    const auto bytes = record.str();
    std::clog << bytes << std::flush;
    if (file.is_open()) {
      file << bytes << std::flush;
      if (!file) {
        std::clog << timestamp << " [ERROR] [logging] Cannot write diagnostic log file\n";
        file.close();
      }
    }
  }
};
inline Sink &sink() {
  static Sink value;
  return value;
}
inline void write(Level level, std::string_view category, std::string_view message) {
  sink().write(level, category, message);
}
} // namespace openbus::log
