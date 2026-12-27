#pragma once

#include "workspace.hpp"

#include <iosfwd>

namespace openbus::editor {

// The survey streams diagnostics and retains aggregate counts. Only the
// current world tile, small summaries and optional lamp lists stay live.
enum class Survey { Validate, Find, Dependencies, Lightmaps };
struct Report {
    std::size_t tiles{}, unavailable{}, failed{}, objects{}, splines{}, warnings{}, duplicates{}, dangling{}, seams{};
    std::size_t matches{}, resources{}, missing{}, unreadable{}, lamps{}, baked{}, compared{};
    std::uint64_t components{}, active{}, difference{}, exact{};
};

Report survey(Workspace&,std::optional<TileId> owner,Survey mode,std::string_view filter,std::ostream&);

struct TrackReport {
    std::size_t tiles{}, unavailable{}, failed{}, tracks{}, links{}, paths{}, invalid{}, disconnected{}, empty{};
};
TrackReport tracks(Workspace&,std::optional<TileId>,std::ostream&);

// A fresh in-memory light field of the active project for the owning tile.
// Unlike the survey, this keeps no neighbourhood data after returning.
std::shared_ptr<const Image> preview_lightmap(Workspace&,std::size_t index);

} // namespace openbus::editor
