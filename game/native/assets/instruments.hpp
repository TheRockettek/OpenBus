#pragma once

#include "scene.hpp"

#include <memory>
#include <span>

namespace openbus::assets {

// Original markings on the generated instrument panel. Each panel starts
// with local top-left UVs, then maps into its padded square in this atlas.
enum class InstrumentFace {
    Speed, Revs, Drive, Neutral, Reverse, Parking, Engine, Front, Rear, Lights, Wiper, Grain
};

inline constexpr auto instruments_texture=":fitted/instruments";
const std::shared_ptr<const Image>& instrument_image();
void instrument_uv(std::span<Vertex>,InstrumentFace);

} // namespace openbus::assets
