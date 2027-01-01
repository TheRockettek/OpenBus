#pragma once

#include "graph.hpp"
#include "traffic_audio.hpp"

#include <condition_variable>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace openbus::audio::detail {

struct Clip {
  // The installed packs mostly use mono or stereo 16-bit samples.
  // Keep their native precision until the mix without an expanded copy.
  std::vector<std::int16_t> pcm;
  std::vector<float> data;
  int rate = 0;
  bool mono = false;
  std::size_t frames() const {
    return pcm.empty() ? data.size() / 2 : mono ? pcm.size() : pcm.size() / 2;
  }
  std::size_t bytes() const {
    return data.size() * sizeof(float) + pcm.size() * sizeof(std::int16_t);
  }
};

bool effect_file(const std::string &name);
std::unique_ptr<Clip> decode(const std::filesystem::path &, std::size_t remaining);

struct MobileControl {
  std::unique_ptr<MobileProgram> controller;
  float standard_brake = 1.6f;
  bool script_error{};
};

Graph mobile_graph(const Content &, const std::filesystem::path &source);
MobileControl mobile_control(const Content &, const std::filesystem::path &,
                             ScriptPolicy);

// Speculative data owns its files, never a pointer into the playing mixer.
// Only the normal profile request can assign an ID or charge the clip cache.
struct PreparedBank {
  Graph graph;
  std::unordered_map<std::string, std::filesystem::path> paths;
  std::unordered_map<std::filesystem::path, std::unique_ptr<Clip>> clips;
};

struct PreparedProfile {
  std::filesystem::path path, source;
  MobileControl control;
  std::shared_ptr<PreparedBank> bank;
};

class ProfileReader {
public:
  explicit ProfileReader(const Content &);
  bool request(const std::filesystem::path &, ScriptPolicy);
  std::unique_ptr<PreparedProfile> take(const std::filesystem::path &, ScriptPolicy);

private:
  struct Request;
  Content content;
  std::mutex mutex;
  std::condition_variable_any wake;
  std::vector<std::shared_ptr<Request>> requests;
  struct Staged {
    std::weak_ptr<PreparedBank> bank;
    std::size_t bytes{};
  };
  // Reader-only metadata. After publication the worker never accesses
  // the bank contents, including when another coach shares this graph.
  std::unordered_map<std::filesystem::path, Staged> staged;
  // Stop and join before destroying the queue, resolver and synchronization.
  std::jthread worker;
  void run(std::stop_token);
  std::unique_ptr<PreparedProfile> read(const Request &, std::stop_token);
};

} // namespace openbus::audio::detail
