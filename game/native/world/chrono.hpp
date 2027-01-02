#pragma once

#include "detail.hpp"

#include <unordered_set>

namespace openbus::world::detail {

// Sparse date-specific overrides, indexed once per map. Most tiles have no
// changes. The parser opens only the active layers for the requested tile.
class Overlays {
    std::unordered_map<std::string,std::vector<fs::path>> files;
public:
    Overlays() = default;
    Overlays(const fs::path& map_directory, std::chrono::year_month_day date);
    void apply(const fs::path& base, Tile& tile, Layout& layout) const;
};

struct Changes {
    std::unordered_map<Id,std::size_t> objects, splines;
    std::unordered_set<Id> removed_objects, removed_splines;
    void finish(Tile& tile, Layout& layout) const;
};

// Shared .map grammar. Chrono records can select earlier items for edits.
// Indices are kept stable until the last file for this tile has been read.
void append_layout(const fs::path& file, Tile& tile, Layout& layout, Changes* changes, const std::string* source=nullptr, std::vector<SegmentRange>* ranges=nullptr);

} // namespace openbus::world::detail
