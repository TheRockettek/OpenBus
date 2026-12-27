#pragma once

#include <array>
#include <bitset>
#include <cstdint>
#include <string>
#include <string_view>

namespace openbus::render {

// Provenance is independent of material flags, draw order and visibility.
// External frame producers may leave source at Other.
enum class Layer : std::uint8_t {
    Terrain, Roads, Water, Scenery, Parked, Cars, Pedestrians, Services, Rail,
    Player, Drivers, Passengers, Fare, Other,
    Mirrors, Shadows, Contacts, Lights, Flares, Headlights, GroundLights,
    Particles, Precipitation, Sky, Fog, Textures, Count
};
struct LayerInfo {
    std::string_view key,label,description;
};
inline constexpr std::array<LayerInfo,static_cast<std::size_t>(Layer::Count)> layers{{
    {"terrain","Terrain","Height grids, colour and ground detail"},
    {"roads","Roads","Spline ribbons and drivable surface objects"},
    {"water","Water","Tile water geometry"},
    {"scenery","Scenery","Buildings, trees, signals and animated props"},
    {"parked","Parked vehicles","Stationary vehicle models and their footprints"},
    {"cars","Moving cars","Local road traffic"},
    {"pedestrians","Pedestrians","Street walkers and people outside a vehicle"},
    {"services","Scheduled buses","Local timetable bus models and fitted lights"},
    {"rail","Rail","Train cars, bogies and visible rail equipment"},
    {"player","Player vehicle","Body, trailers, cab and mirrors"},
    {"drivers","Drivers","Seated drivers in the player and scheduled buses"},
    {"passengers","Passengers","Seated and standing passengers inside the player bus"},
    {"fare","Ticket desk","Loose fare pieces in the cab"},
    {"other","Other geometry","Draws without more specific origin information"},
    {"mirrors","Mirror views","Secondary cameras and live reflection textures"},
    {"shadows","Sun shadows","Directional shadow depth pass"},
    {"contacts","Contact shadows","Footprints on drivable surfaces"},
    {"lights","Local lights","Local point lights from models and scenery"},
    {"flares","Flares","Visible lamp sprites"},
    {"headlights","Headlight beam","Player vehicle headlight projection"},
    {"ground-lights","Ground lighting","Baked terrain irradiance"},
    {"particles","Particles","Emitter sprites including exhaust"},
    {"precipitation","Precipitation","Screen rain and snowfall, retaining surface wetness"},
    {"sky","Sky","Sky, clouds, sun, moon and stars"},
    {"fog","Fog","Distance haze"},
    {"textures","Material textures","Surface images and auxiliary material maps"}
}};
constexpr std::size_t index(Layer layer) {return static_cast<std::size_t>(layer);}
using LayerMask=std::bitset<layers.size()>;
using LayerCounts=std::array<std::size_t,layers.size()>;
struct Source {
    Layer layer=Layer::Other;
    std::uint64_t id=0;
    // An optional enclosing model. Hiding a bus should also hide its driver.
    Layer parent=Layer::Other;
};
struct Frame;

LayerMask parse_layers(std::string_view);
std::string layer_names(LayerMask);
LayerCounts count_layers(const Frame&);
// Destructively filter one presentation snapshot before planning. Meshes,
// shared images, simulation services and other snapshots are untouched.
void filter(Frame&,LayerMask);

class LayerScope {
    Frame& frame;
    Source source;
    std::size_t draws,contacts,lights,flares;
public:
    LayerScope(Frame&,Layer,std::uint64_t id=0,Layer parent=Layer::Other);
    LayerScope(const LayerScope&)=delete;
    LayerScope& operator=(const LayerScope&)=delete;
    ~LayerScope();
};
} // namespace openbus::render
