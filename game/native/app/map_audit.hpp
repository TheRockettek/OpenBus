#pragma once

#include "content.hpp"

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace openbus::app {

enum class AuditKind {
  Object,
  Spline,
  Vehicle,
  Human,
  Tile,
  Dependency,
  Count
};
inline constexpr std::array audit_labels{
    "Objects",
    "Splines",
    "AI vehicles / trains",
    "Humans / drivers",
    "Tile / terrain files",
    "Model, texture, sound / script files"};
struct AuditCount {
  std::size_t total{}, missing{};
};
struct MapAudit {
  std::array<AuditCount, audit_labels.size()> counts{};
  std::vector<std::string> missing, warnings;
};

enum class AuditPhase { Map, Rosters, Chrono, Report, Complete };
using AuditProgress = std::function<void(AuditPhase, std::size_t checked)>;

// Read authored references across the entire map, including inactive Chrono
// layers. Each category counts distinct paths, independent of placement count.
MapAudit audit_map(const Content &, const std::filesystem::path &,
                   const AuditProgress & = {});

} // namespace openbus::app
