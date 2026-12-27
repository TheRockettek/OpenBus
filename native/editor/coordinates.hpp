#pragma once

#include "controller.hpp"

namespace openbus::editor {
void describe_origin(const Workspace&,std::ostream&);
void describe_point(const Workspace&,TileId,double x,double z,std::optional<double> y,std::ostream&);
void locate(Controller&,Geographic,bool supplied_height,std::ostream&);
void coverage(Workspace&,std::optional<TileId>,std::ostream&);
void describe_atlas(Workspace&,std::optional<TileId> target,std::ostream&);
void profile(const Workspace&,TileId target,std::ostream&);
} // namespace openbus::editor
