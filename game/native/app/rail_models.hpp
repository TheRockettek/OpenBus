#pragma once

#include "assets/rolling_stock.hpp"
#include "rail.hpp"

#include <deque>
#include <future>
#include <map>
#include <optional>

namespace openbus::render { struct Frame; }

namespace openbus::app {
class Session;

// Presentation-owned read-ahead for complete coaches and their attachments.
// Only a demand lookup publishes a model or reports an unavailable file.
class RailModels {
public:
  void anticipate(const Session &, render::Frame &);
  const assets::RailVisual *get(Session &, const std::filesystem::path &, bool standins);

private:
  using Path = std::filesystem::path;
  struct Preview {
    assets::RailVisual visual;
    std::vector<Path> images;
  };
  struct Job {
    RailModelFile source;
    bool standins;
    std::future<Preview> pending;
    std::optional<assets::RailVisual> ready;
  };
  std::map<Path, std::optional<assets::RailVisual>> active;
  std::vector<Job> jobs;
  std::vector<RailModelFile> requested;
  std::size_t next{};
  int scanned = -1;
  std::deque<Path> images;
  static Preview read(const Content &, assets::Library, const Path &, bool);
  void finish(Job &);
};

} // namespace openbus::app
