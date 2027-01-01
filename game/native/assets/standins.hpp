#pragma once

#include "assets.hpp"

namespace openbus::assets {

// Optional original geometry for a subset of scenery categories. Call only
// when no visible instance could be loaded. Unknown categories return null.
std::shared_ptr<const Mesh> standin(const ModelInfo& info);
// Permit static smoke only where the replacement has a matching outlet.
bool standin_supports_emitters(const Mesh& mesh, const ModelInfo& info);
// RGB emission for a currently active signal material, in linear light.
// The host supplies the phase and leaves all inactive channels unlit.
Point3 standin_signal_color(const ModelInfo& info, std::string_view channel);
// Room and fixture glow, plus street and stop text slots when present.
// Empty when no channels are required.
std::vector<MaterialBinding> standin_bindings(const Mesh& mesh, int night_mode = 0);
// Original moving pieces for clocks whose base came from standin().
std::vector<Instance> standin_attachments(const ModelInfo& info, float seconds);

} // namespace openbus::assets
