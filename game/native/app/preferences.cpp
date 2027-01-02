#include "preferences.hpp"
#include "user_files.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace openbus::app {
namespace {
using O = Options;
constexpr std::string_view signature = "OMSI_NATIVE_SETTINGS 1";
constexpr auto display = Page::Display, sound = Page::Sound,
               simulation = Page::Simulation;
constexpr Preference fields[] = {
    {"max-fps", "Frame rate limit",
     "Cap frames per second to reduce GPU load and heat. Unlimited lets the "
     "renderer run as fast as possible.",
     display, &O::max_fps, 0, 500, 5},
    {"vsync", "VSync",
     "Match the display refresh to reduce tearing. This can limit frame rate "
     "and add input delay.",
     display, &O::vsync, 0, 1, 1},
    {"mirrors", "Live mirrors",
     "Show live reflections in the cab. Turning this off saves the work of "
     "drawing each reflected view.",
     display, &O::mirrors, 0, 1, 1},
    {"mirror-size", "Maximum mirror resolution",
     "Higher resolutions sharpen distant details in mirrors but require more "
     "GPU work.",
     display, &O::mirror_size, 64, 1024, 1},
    {"mirror-interval", "Mirror update interval",
     "Refresh mirrors less often to save rendering time. Reflected traffic may "
     "move less smoothly.",
     display, &O::mirror_interval, 1, 4, 1},
    {"mirror-fps", "Mirror FPS limit",
     "Limit how many times each mirror refreshes per second, independently of "
     "the main view.",
     display, &O::mirror_fps, 0, 500, 1},
    {"dynamic-mirrors", "Dynamic mirror resolution",
     "Lower the resolution of mirrors that occupy less screen space.", display,
     &O::dynamic_mirrors, 0, 1, 1},
    {"stagger-mirrors", "Stagger mirror updates",
     "Spread mirror updates across frames when the refresh interval is longer "
     "than one frame.",
     display, &O::stagger_mirrors, 0, 1, 1},
    {"mipmaps", "Texture mipmaps",
     "Use smaller textures in the distance to reduce shimmer on roads and "
     "buildings.",
     display, &O::mipmaps, 0, 1, 1},
    {"shadows", "Shadows",
     "Show sun shadows and soft contact shadows beneath vehicles and people.",
     display, &O::shadows, 0, 1, 1},
    {"particle-limit", "Smoke and spray limit",
     "Limit smoke and spray on screen. Lower values reduce clutter and GPU "
     "work. Zero hides both.",
     display, &O::particle_limit, 0, 2048, 100},
    {"volume", "Master volume",
     "Adjust all game sounds together. If you started without audio, restart "
     "with audio enabled.",
     sound, &O::volume, 0, 1, .05},
    {"sound-doppler", "Doppler effect",
     "Change the pitch of passing sounds as their source approaches or moves "
     "away.",
     sound, &O::sound_doppler, 0, 1, 1},
    {"traffic-audio", "Vehicle sounds",
     "Include nearby road vehicles, buses and trains in the sound mix.", sound,
     &O::traffic_audio, 0, 1, 1},
    {"scenery-audio", "Scenery sounds",
     "Include scripted map emitters such as birds, crossings and public "
     "places.",
     sound, &O::scenery_audio, 0, 1, 1},
    {"ai-script-interval", "Vehicle update rate",
     "Update distant vehicle sounds less often to save CPU time. Lower rates "
     "can make changes sound abrupt.",
     sound, &O::ai_script_interval, 1, 5, 1},
    {"ai-script-near", "Full-rate vehicle range",
     "Keep vehicle sounds within this distance at 50 Hz. Off uses the selected "
     "update rate everywhere.",
     sound, &O::ai_script_near, 0, 65, 5},
    {"scenery-script-interval", "Scenery update rate",
     "Choose how often distant scenery sounds update. A lower rate saves CPU "
     "time.",
     sound, &O::scenery_script_interval, 1, 5, 1},
    {"scenery-script-near", "Full-rate scenery range",
     "Keep nearby scenery sounds at 50 Hz. Off uses the selected update rate "
     "everywhere.",
     sound, &O::scenery_script_near, 0, 360, 5},
    {"range", "View distance",
     "Load terrain and scenery farther ahead. Longer distances increase memory "
     "use and loading time.",
     simulation, &O::range, 80, 1200, 50},
    {"min-object-size", "Minimum object size",
     "Fade and hide objects that look small from your viewpoint. Zero keeps "
     "all sizes visible.",
     display, &O::min_object_size, 0, .2f, .002},
    {"min-mirror-object-size", "Minimum mirror object size",
     "Fade small objects sooner in reflections. Zero disables this size "
     "filter.",
     display, &O::min_mirror_object_size, 0, .2f, .002},
    {"max-complexity", "Scenery complexity",
     "Lower levels hide optional scenery placed by the map author. All shows "
     "every level.",
     display, &O::max_complexity, 0, 5, 1},
    {"mirror-min-pixels", "Mirror pixel threshold",
     "Fade objects smaller than this many pixels in mirrors. Zero disables the "
     "pixel filter.",
     display, &O::mirror_min_pixels, 0, 8, 1},
    {"mirror-range", "Mirror distance",
     "Limit how far mirrors can see. Full distance uses the main view "
     "distance.",
     display, &O::mirror_range, 0, 1500, 50},
    {"cars", "Road traffic",
     "Set the target number of moving road vehicles. More traffic increases "
     "simulation work.",
     simulation, &O::cars, 0, 500, 5},
    {"walkers", "Pedestrians",
     "Target number of walkers on the map. Cabin passengers are separate.",
     simulation, &O::walkers, 0, 500, 5},
    {"buses", "Scheduled buses",
     "Limit the number of scheduled buses running nearby. Available services "
     "depend on the timetable.",
     simulation, &O::buses, 0, 100, 2},
    {"traffic-interval", "Traffic update interval",
     "At 25 Hz, cars update less often and their motion is smoothed between "
     "updates. 50 Hz uses more CPU time.",
     simulation, &O::traffic_interval, 1, 2, 1},
    {"traffic-model", "Car following",
     "Adaptive cars vary their spacing, braking and reaction time.", simulation,
     &O::adaptive_traffic, 0, 1, 1},
    {"seamless-traffic", "Seamless car spawning",
     "Introduce new cars away from your bus at cruising speed with space to "
     "merge.",
     simulation, &O::seamless_traffic, 0, 1, 1},
    {"parking", "Parked cars",
     "Share of eligible parking positions that should have a vehicle.",
     simulation, &O::parking, 0, 1, .05},
    {"collisions", "Collisions",
     "Detect impacts with traffic and solid scenery during manual driving. "
     "AUTO can still pass through obstacles.",
     simulation, &O::collisions, 0, 1, 1},
    {"ticket-mode", "Ticket selling",
     "Easy gives change automatically. Advanced asks you to count it out. AUTO "
     "handles both.",
     simulation, &O::ticket_mode, 0, 2, 1},
    {"map-demand", "Demand by time",
     "Vary passenger arrivals by time of day using the map's demand curve.",
     simulation, &O::map_demand, 0, 1, 1},
    {"passenger-factor", "Passenger demand",
     "Percentage of normal demand at stations. The bus capacity stays the "
     "same.",
     simulation, &O::passenger_factor, 0, 500, 10},
    {"wear", "Vehicle lifetime",
     "Scale the vehicle lifetime used by its scripts. The effect depends on "
     "the bus.",
     simulation, &O::wear_lifespan, 0, 4, 1},
    {"auto-start-bus", "Start new buses",
     "Start a new journey with the engine running and the driver light on.",
     simulation, &O::auto_start_bus, 0, 1, 1},
    {"auto-indicators", "Indicator cancellation",
     "Cancel after a turn and steering return. Applies to the next journey.",
     simulation, &O::auto_indicators, 0, 1, 1},
    {"auto-heating", "Automatic heating",
     "Target 17 C and open supported windows above 24 C. Next journey.",
     simulation, &O::auto_heating, 0, 1, 1},
    {"auto-metar", "Use nearest METAR",
     "Fetch NOAA weather for a new journey. Choose another station in Weather.",
     simulation, &O::auto_metar, 0, 1, 1},
    {"auto-lights", "Automatic headlights",
     "Use dipped beams at dusk. At night, restore full beams after two "
     "seconds without vehicles ahead.",
     simulation, &O::auto_lights, 0, 1, 1},
    {"auto-interior-lights", "Automatic interior lights",
     "Switch passenger lighting at dusk and dawn. Next journey.", simulation,
     &O::auto_interior_lights, 0, 1, 1},
    {"auto-doors", "Automatic doors",
     "Open and close doors at stationary scheduled stops. Next journey.",
     simulation, &O::auto_doors, 0, 1, 1},
    {"tyre-response", "Tyre grip response",
     "Vary grip by wheel load and speed on wet or snowy roads. Next journey.",
     simulation, &O::tyre_response, 0, 100, 5},
    {"suspension-response", "Suspension response",
     "Spread changes in road height over the suspension step. Next journey.",
     simulation, &O::suspension_response, 0, 100, 5},
    {"passenger-balance", "Passenger balance",
     "Shift weight as riders walk or take seats, including in articulated "
     "sections. Next journey.",
     simulation, &O::passenger_balance, 0, 100, 5},
    {"junction-grades", "Junction slopes",
     "Match marked junctions to the height of connecting roads. Next journey.",
     simulation, &O::junction_grades, 0, 1, 1},
    {"auto-clearance", "AUTO clearance",
     "Help AUTO steer rigid buses around fixed obstacles on tight corners.",
     simulation, &O::auto_clearance, 0, 1, 1},
    {"remote-buses", "Show online buses in 3D",
     "Turn off to keep only the minimap markers.", display, &O::remote_buses, 0,
     1, 1},
    {"map-theme", "Map theme",
     "Set colours for both maps. OLED uses black ground. OpenBus matches the "
     "menu.",
     display, &O::map_theme, 0, 3, 1},
    {"minimap-3d", "Perspective minimap",
     "Tilt the map towards the horizon to see more road ahead. Turn off for a "
     "top-down view.",
     display, &O::minimap_3d, 0, 1, 1},
    {"minimap-buildings", "Minimap buildings",
     "Show simplified buildings on the perspective map to help you recognise "
     "junctions.",
     display, &O::minimap_buildings, 0, 1, 1},
    {"baked-minimap", "Top-down roads",
     "Reuse a cached road image on the top-down map. Edges may look softer. "
     "Vehicles and routes still update live.",
     display, &O::baked_minimap, 0, 1, 1},
    {"batch-opaque-scenery", "Scenery renderer",
     "Group scenery draws to reduce CPU work. Overlapping surfaces at the same "
     "depth may look different.",
     display, &O::batch_opaque_scenery, 0, 1, 1},
    {"persistent-commands", "Persistent draws",
     "Reuse unchanged Vulkan draw commands to reduce CPU work between frames.",
     display, &O::persistent_commands, 0, 1, 1},
    {"spatial-culling", "Map hierarchy",
     "Skip groups of scenery outside the camera view. The benefit depends on "
     "the map and shadows.",
     display, &O::spatial_culling, 0, 1, 1},
    {"ordered-instances", "Ordered instances",
     "Draw matching road and scenery pieces together while keeping their "
     "original order.",
     display, &O::ordered_instances, 0, 1, 1},
    {"mirror-hierarchy", "Mirror hierarchy",
     "Check scenery in groups for each mirror so the renderer can skip areas "
     "outside its view.",
     display, &O::mirror_hierarchy, 0, 1, 1},
    {"gpu-commands", "GPU draw assembly",
     "Build draw commands on supported Vulkan GPUs. This can help when the CPU "
     "limits frame rate.",
     display, &O::gpu_commands, 0, 1, 1},
    {"tile-lookahead", "Extended streaming",
     "Prepare scenery up to 192 m ahead instead of 96 m. This can reduce "
     "loading pauses at higher speeds.",
     display, &O::tile_lookahead, 0, 1, 1},
    {"terrain-cache", "Terrain cache",
     "Save prepared terrain to disk for future journeys. This uses extra "
     "storage and skips map editor projects.",
     display, &O::terrain_cache, 0, 1, 1},
    {"traffic-bounds", "Traffic bounds",
     "Check fewer nearby cars when testing scheduled bus movements. The final "
     "contact checks stay the same.",
     display, &O::traffic_bounds, 0, 1, 1},
    {"static-occlusion", "Scenery occlusion",
     "Skip scenery behind solid walls. Turn this off if objects disappear "
     "through gaps or windows.",
     display, &O::static_occlusion, 0, 1, 1},
    {"anisotropy", "Anisotropic filtering",
     "Keep road markings and other textures sharp when viewed at a shallow "
     "angle.",
     display, &O::anisotropy, 1, 16, 1},
    {"scenery-lod", "Scenery level of detail",
     "Simplify distant scenery to reduce geometry. Stronger levels can change "
     "silhouettes. Requires meshoptimizer.",
     display, &O::scenery_lod, 0, 3, 1},
    {"render-scale", "World render scale",
     "Below 100% renders fewer pixels for more speed. Above 100% sharpens the "
     "world. Menus stay at native resolution.",
     display, &O::render_scale, 50, 200, 10},
    {"panini", "Panini projection",
     "Reduce stretching near the edges of wide views. Stronger correction can "
     "crop the top and bottom.",
     display, &O::panini, 0, 1, .1},
    {"panini-squeeze", "Panini vertical squeeze",
     "Preserve more of the vertical view when Panini projection is active. "
     "Higher values can bend horizontal lines.",
     display, &O::panini_squeeze, 0, 1, .1},
    {"supersampling", "Supersampling",
     "Double the selected render scale up to 200% to smooth edges. This can "
     "greatly increase GPU load.",
     display, &O::supersampling, 0, 1, 1},
    {"edge-aa", "Spatial edge smoothing",
     "Soften jagged edges in the world image without changing menu text.",
     display, &O::edge_aa, 0, 1, 1},
    {"temporal-upscaler", "Temporal upscaler",
     "Reconstruct detail from earlier frames. Choose a supported GPU "
     "technology and lower the render scale for speed.",
     display, &O::temporal_upscaler, 0, 3, 1},
    {"frame-generation", "Frame generation",
     "Insert extra frames on supported GPUs for smoother motion. This does not "
     "increase the simulation rate.",
     display, &O::frame_generation, 0, 2, 1},
    {"motion-vectors", "Motion vector debug",
     "Show how pixels move between frames to diagnose ghosting. Turn off for "
     "normal driving.",
     display, &O::motion_vectors, 0, 1, 1},
    {"fsr1", "Spatial upscaler",
     "Sharpen the world below 100% render scale using AMD FSR 1. This replaces "
     "linear scaling and edge smoothing.",
     display, &O::fsr1, 0, 1, 1},
    {"cascades", "Cascaded shadows",
     "Use a second shadow map to sharpen nearby shadows. Requires shadows and "
     "adds GPU work.",
     display, &O::cascades, 0, 1, 1},
    {"cascade-extent", "Near cascade radius",
     "Choose the area covered by the near shadow map. A smaller area gives "
     "sharper shadows close to the bus.",
     display, &O::cascade_extent, 8, 48, 2},
    {"smaa", "SMAA 1x",
     "Smooth jagged outlines by detecting edge patterns in the current frame.",
     display, &O::smaa, 0, 1, 1},
    {"smaa-threshold", "SMAA edge threshold",
     "Lower values detect more edges for SMAA, including fine texture details.",
     display, &O::smaa_threshold, .05, .25, .025},
    {"smaa-steps", "SMAA search steps",
     "Allow SMAA to follow longer edges. More steps can smooth long diagonals "
     "at higher GPU cost.",
     display, &O::smaa_steps, 4, 32, 4},
    {"taa", "Temporal AA history",
     "Blend earlier frames to reduce shimmer in motion. Stronger blending can "
     "leave trails behind moving objects.",
     display, &O::taa, 0, .95, .05},
    {"ao", "Ambient occlusion",
     "Darken corners and gaps where nearby surfaces block light. Only visible "
     "geometry contributes.",
     display, &O::ao, 0, 1, .05},
    {"ao-radius", "Shadow radius",
     "Set how far ambient occlusion looks for surfaces that shade each other.",
     display, &O::ao_radius, .25, 5, .25},
    {"screen-wetness", "Screen-space wetness",
     "Reflect visible scenery on wet ground. Objects outside the screen cannot "
     "appear in these reflections.",
     display, &O::screen_wetness, 0, 1, .05},
    {"reflection-range", "Reflection range",
     "Trace wet reflections farther across the scene. Longer searches can cost "
     "more GPU time.",
     display, &O::reflection_range, 4, 40, 2},
    {"gi", "Indirect light strength",
     "Bounce colour between nearby visible surfaces to simulate indirect "
     "light.",
     display, &O::gi, 0, 1, .05},
    {"gi-radius", "Light bounce radius",
     "Choose how far nearby surfaces can spread indirect light and colour.",
     display, &O::gi_radius, .5, 8, .5},
    {"auto-exposure", "Auto exposure",
     "Adjust brightness as you drive between light and dark areas, such as "
     "entering a tunnel.",
     display, &O::auto_exposure, 0, 1, .05},
    {"exposure-speed", "Exposure speed",
     "Higher values adapt faster to changing light when automatic exposure is "
     "enabled.",
     display, &O::exposure_speed, .25, 4, .25},
    {"hdr", "HDR tone mapping",
     "Compress bright highlights and dark shadows into the display range. "
     "Output stays SDR.",
     display, &O::hdr, 0, 1, 1},
    {"exposure", "HDR exposure",
     "Brighten or darken the scene with HDR tone mapping enabled. One extra "
     "stop doubles exposure.",
     display, &O::exposure, -4, 4, .25},
    {"bloom", "Bloom strength",
     "Add a soft glow around headlights and bright surfaces.", display,
     &O::bloom, 0, 1, .05},
    {"bloom-threshold", "Bloom threshold",
     "Raise the threshold to restrict bloom to brighter highlights.", display,
     &O::bloom_threshold, 0, 4, .1},
    {"bloom-radius", "Bloom radius",
     "Increase the distance that glow spreads around bright areas.", display,
     &O::bloom_radius, 1, 16, 1},
    {"surface-wetness", "Surface wetness",
     "Darken wet ground and add a sheen when the weather makes roads wet.",
     display, &O::wetness, 0, 1, .05},
    {"scattering", "Atmospheric scattering",
     "Simulate sunlight scattered by the atmosphere to change sky colour and "
     "distant haze.",
     display, &O::scattering, 0, 1, .05},
    {"height-fog", "Height fog",
     "Add low-lying fog that fades distant scenery. Higher values make the fog "
     "denser.",
     display, &O::height_fog, 0, 1, .05},
    {"fog-height", "Fog height",
     "Control how far fog extends upwards. Lower values concentrate fog near "
     "the ground.",
     display, &O::fog_height, 5, 100, 5},
    {"snow-effect", "Enhanced snowfall",
     "Vary the size and movement of falling flakes during snowy weather.",
     display, &O::snow_effect, 0, 1, .05},
    {"snow-size", "Snowflake size",
     "Adjust the size of flakes when enhanced snowfall is active.", display,
     &O::snow_size, .5, 2, .1},
    {"route-markers", "Route help arrows",
     "Display the map's authored route guidance arrows.", display,
     &O::route_markers, 0, 1, 1},
    {"speed-units", "Speed units",
     "Auto follows the map's speed limit units. Choose mph or km/h to override "
     "it.",
     display, &O::speed_units, 0, 2, 1},
    {"free-camera-speed", "Free camera speed",
     "Travel speed in metres per second. Hold Shift to fly faster.", display,
     &O::free_camera_speed, 1, 50, 1},
    {"camera-transition", "Interior camera transition",
     "Set how long it takes to move between interior cameras. Zero switches "
     "instantly.",
     display, &O::camera_transition_ms, 0, 1000, 100},
    {"driving-aids", "Driving overlay", "Show the driving overlay on startup.",
     display, &O::driving_aids, 0, 1, 1},
    {"hud-avoid-mirrors", "Avoid mirrors",
     "Move overlay elements away from visible cab mirrors.", display,
     &O::hud_avoid_mirrors, 0, 1, 1},
    {"hud-padding-x", "Horizontal padding",
     "Move overlay items in from the left and right edges of the window.",
     display, &O::hud_padding_x, 0, 4096, 16},
    {"hud-padding-y", "Vertical padding",
     "Move overlay items in from the top and bottom edges of the window.",
     display, &O::hud_padding_y, 0, 2160, 8},
    {"ui-scale", "Interface scale",
     "Auto adjusts menus and the HUD as the window changes. Drag to set 50 to "
     "150% or use arrows for 1% steps.",
     display, &O::ui_scale, 50, 150, 1},
    {"player-driver", "Show player driver",
     "Show the driver of your bus outside the cab.", display, &O::player_driver,
     0, 1, 1},
};
const Preference &field(std::string_view name) {
  for (const auto &f : fields)
    if (f.name == name)
      return f;
  throw std::invalid_argument("unknown setting '" + std::string(name) + "'");
}
double number(std::string_view text) {
  double value{};
  const auto [end, ec] =
      std::from_chars(text.data(), text.data() + text.size(), value);
  if (ec != std::errc{} || end != text.data() + text.size() ||
      !std::isfinite(value))
    throw std::invalid_argument("expected a finite numeric setting");
  return value;
}
void check_file(const fs::path &path) {
  if (fs::is_symlink(path) || !fs::is_regular_file(path) ||
      fs::file_size(path) > 256 * 1024)
    throw std::invalid_argument(
        "expected a regular settings file up to 256 KiB");
}
std::string trimmed(std::string text) {
  const auto start = text.find_first_not_of(" \t\r");
  return start == std::string::npos
             ? std::string{}
             : text.substr(start, text.find_last_not_of(" \t\r") - start + 1);
}
fs::path preset_file(const Content &content, const fs::path &name) {
  if (key(name.string()) == "current" || key(name.string()) == "options.cfg")
    return content.require("options.cfg");
  if (name.empty() || name.has_parent_path() ||
      name.string().find_first_of("\\:\r\n") != std::string::npos ||
      key(name.extension().string()) != ".oop")
    throw std::invalid_argument(
        "choose a listed preset name with --list-presets");
  return content.require("option_presets", name);
}
} // namespace

std::span<const Preference> preferences() { return fields; }
double Preference::get(const Options &o) const {
  return std::visit([&](auto ptr) { return static_cast<double>(o.*ptr); },
                    member);
}
void Preference::set(Options &o, double value) const {
  if (!std::isfinite(value) ||
      (value < minimum && !(name == "ui-scale" && value == 0)) ||
      value > maximum ||
      (!std::holds_alternative<float Options::*>(member) &&
       value != std::trunc(value)) ||
      (name == "max-fps" && value > 0 && value < 5) ||
      (name == "mirror-range" && value > 0 && value < 50) ||
      (name == "mirror-size" &&
       (static_cast<int>(value) & (static_cast<int>(value) - 1))))
    throw std::invalid_argument("out-of-range value for " + std::string(name));
  std::visit(
      [&](auto ptr) {
        using T = std::remove_cvref_t<decltype(o.*ptr)>;
        o.*ptr = static_cast<T>(value);
      },
      member);
}
bool Preference::explicit_value(const Options &o) const {
  if (name == "frame-generation" &&
      (o.specified.contains("--dlss-frame-generation") ||
       o.specified.contains("--no-dlss-frame-generation")))
    return true;
  if (name == "temporal-upscaler")
    return o.specified.contains("--dlss") ||
           o.specified.contains("--no-dlss") ||
           o.specified.contains("--fsr3") ||
           o.specified.contains("--no-fsr3") ||
           o.specified.contains("--xess") || o.specified.contains("--no-xess");
  if (o.specified.contains("--no-traffic") &&
      (name == "cars" || name == "walkers" || name == "buses"))
    return true;
  return o.specified.contains("--" + std::string(name)) ||
         o.specified.contains("--no-" + std::string(name));
}
void Preference::change(Options &o, int direction) const {
  double next = get(o);
  if (name == "ui-scale" && next == 0)
    next = 100;
  if (std::holds_alternative<bool Options::*>(member))
    next = next == 0 ? 1 : 0;
  else if (name == "anisotropy")
    next = direction < 0 ? std::max(1., next / 2) : next * 2;
  else if (name == "mirror-size")
    next *= direction < 0 ? .5 : 2;
  else {
    next += step * direction;
    if ((name == "max-fps" && next < 5) ||
        (name == "mirror-range" && next < 50))
      next = 0;
    if (std::abs(next) < .000001)
      next = 0;
  }
  set(o, std::clamp(next, minimum, maximum));
}
bool Preference::driving_response() const {
  return name == "tyre-response" || name == "suspension-response" ||
         name == "passenger-balance";
}
std::string Preference::display(const Options &o) const {
  if (name == "map-theme") {
    constexpr std::array names{"Light", "Dark", "OLED", "OpenBus"};
    return names.at(static_cast<std::size_t>(o.map_theme));
  }
  if (name == "speed-units")
    return o.speed_units == 1 ? "mph" : o.speed_units == 2 ? "km/h" : "Auto";
  if (name == "free-camera-speed")
    return std::to_string(o.free_camera_speed) + " m/s";
  if (name == "camera-transition")
    return o.camera_transition_ms
               ? std::to_string(o.camera_transition_ms) + " ms"
               : "Instant";
  if (name == "panini")
    return o.panini == 0 ? "Off"
                         : std::to_string(std::lround(o.panini * 100)) + " %";
  if (name == "panini-squeeze")
    return std::to_string(std::lround(o.panini_squeeze * 100)) + " %";
  if (name == "supersampling")
    return o.supersampling ? "2x SSAA" : "Off";
  if (name == "frame-generation") {
    constexpr std::array names{"Off", "AMD FSR 3", "NVIDIA DLSS"};
    return names.at(static_cast<std::size_t>(o.frame_generation));
  }
  if (name == "temporal-upscaler") {
    constexpr std::array names{"Off", "NVIDIA DLSS", "AMD FSR 3", "Intel XeSS"};
    return names.at(static_cast<std::size_t>(o.temporal_upscaler));
  }
  if (name == "fsr1")
    return o.fsr1 ? "AMD FSR 1" : "Linear";
  if (name == "baked-minimap")
    return o.baked_minimap ? "Baked" : "Live";
  if (name == "static-occlusion")
    return o.static_occlusion ? "Opaque walls" : "Vanilla";
  if (name == "batch-opaque-scenery")
    return o.batch_opaque_scenery ? "Batched opaque" : "Vanilla";
  if (name == "traffic-model")
    return o.adaptive_traffic ? "Adaptive (IDM)" : "Vanilla";
  if (name == "junction-grades")
    return o.junction_grades ? "Fitted" : "Vanilla";
  if (name == "auto-clearance")
    return o.auto_clearance ? "Predictive" : "Vanilla";
  if (driving_response())
    return get(o) == 0 ? "Vanilla" : std::to_string(int(get(o))) + " %";
  if (std::holds_alternative<bool Options::*>(member))
    return get(o) > 0 ? "On" : "Off";
  if (name == "ticket-mode") {
    constexpr std::array names{"Off", "Easy", "Advanced"};
    return names.at(static_cast<std::size_t>(o.ticket_mode));
  }
  if (name == "traffic-interval")
    return o.traffic_interval == 1 ? "Vanilla (50 Hz)" : "Interpolated (25 Hz)";
  if (name == "ai-script-interval" || name == "scenery-script-interval") {
    if (get(o) == 1)
      return "Vanilla (50 Hz)";
    std::ostringstream out;
    out << std::fixed << std::setprecision(1) << 50 / get(o) << " Hz";
    return out.str();
  }
  if (name == "ai-script-near" || name == "scenery-script-near")
    return get(o) == 0 ? "Off" : std::to_string(std::lround(get(o))) + " m";
  if (name == "ui-scale" && !o.ui_scale)
    return "Auto";
  if (name == "render-scale" || name == "ui-scale")
    return std::to_string(std::lround(get(o))) + " %";
  if (name == "anisotropy")
    return std::to_string(o.anisotropy) + "x";
  if (name == "scenery-lod") {
    constexpr std::array labels{"Vanilla", "Conservative", "Balanced",
                                "Aggressive"};
    return labels.at(static_cast<std::size_t>(o.scenery_lod));
  }
  if (name == "passenger-factor")
    return std::to_string(o.passenger_factor) + " %";
  if (name == "wear") {
    constexpr std::array names{"Minimal", "0.01 ×", "0.1 ×", "Normal", "10 ×"};
    return names.at(static_cast<std::size_t>(o.wear_lifespan));
  }
  if (name == "max-complexity" && o.max_complexity == 5)
    return "All";
  if (name == "mirror-min-pixels")
    return std::to_string(o.mirror_min_pixels) + " px";
  if (name == "mirror-range")
    return o.mirror_range ? std::to_string(o.mirror_range) + " m"
                          : "Full distance";
  if (name == "min-object-size" || name == "min-mirror-object-size") {
    std::ostringstream out;
    out << std::fixed << std::setprecision(3) << get(o);
    return out.str();
  }
  if (name == "parking" || name == "volume")
    return std::to_string(std::lround(get(o) * 100)) + " %";
  if (name == "mirror-interval") {
    constexpr std::array labels{"Every frame", "Every 2 frames",
                                "Every 3 frames", "Every 4 frames"};
    return labels.at(static_cast<std::size_t>(o.mirror_interval - 1));
  }
  if ((name == "max-fps" || name == "mirror-fps") && get(o) == 0)
    return "Unlimited";
  constexpr std::array strengths{"bloom",       "surface-wetness",
                                 "scattering",  "height-fog",
                                 "snow-effect", "taa",
                                 "ao",          "screen-wetness",
                                 "gi",          "auto-exposure"};
  if (std::ranges::find(strengths, name) != strengths.end())
    return get(o) == 0 ? "Off"
                       : std::to_string(std::lround(get(o) * 100)) + " %";
  if (name == "bloom-radius")
    return std::to_string(std::lround(get(o))) + " px";
  constexpr std::array effect_values{
      "smaa-threshold", "exposure",      "cascade-extent",   "bloom-threshold",
      "fog-height",     "ao-radius",     "reflection-range", "gi-radius",
      "snow-size",      "exposure-speed"};
  if (std::ranges::find(effect_values, name) != effect_values.end()) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(name == "smaa-threshold" ? 3 : 2)
        << get(o);
    if (name == "exposure")
      out << " EV";
    else if (name == "cascade-extent" || name == "fog-height" ||
             name == "ao-radius" || name == "reflection-range" ||
             name == "gi-radius")
      out << " m";
    else if (name == "snow-size")
      out << "x";
    else if (name == "exposure-speed")
      out << "/s";
    return out.str();
  }
  if (name == "hud-padding-x" || name == "hud-padding-y")
    return std::to_string(std::lround(get(o))) + " px";
  const auto suffix = name == "range"                               ? " m"
                      : (name == "max-fps" || name == "mirror-fps") ? " fps"
                      : name == "mirror-size"                       ? " px"
                                                                    : "";
  return std::to_string(std::lround(get(o))) + suffix;
}

std::vector<fs::path> installed_presets(const Content &content) {
  std::vector<fs::path> files;
  if (!content.find("options.cfg").empty())
    files.emplace_back("current");
  auto folder = content.find("option_presets");
  if (!folder.empty())
    for (const auto &entry : fs::directory_iterator(folder)) {
      const auto name = entry.path().filename();
      if (entry.is_regular_file() && key(name.extension().string()) == ".oop" &&
          !content.find(folder, name).empty())
        files.push_back(name);
    }
  std::sort(files.begin(), files.end());
  return files;
}

Preferences Preferences::current(const Options &o) {
  Preferences result;
  result.values.hud = o.hud;
  result.values.online = o.online;
  result.values.player_name = o.player_name;
  for (const auto &f : fields)
    f.set(result.values, f.get(o));
  return result;
}
std::string Preferences::encode() const {
  std::ostringstream out;
  out << signature << '\n' << std::setprecision(9);
  Options::validate_player_name(values.player_name);
  out << "online " << values.online << '\n'
      << "player-name " << std::quoted(values.player_name) << '\n';
  for (const auto &f : fields) {
    const auto value = f.get(values);
    if (f.name == "auto-clearance" && value == 0)
      continue;
    out << f.name << ' ' << value << '\n';
  }
  out << "hud-layout " << values.hud.size() << '\n';
  for (const auto &item : values.hud) {
    out << "hud-item " << item.kind << ' ' << item.anchor << ' ' << item.x
        << ' ' << item.y << ' ' << item.scale << ' ' << item.width << ' '
        << item.color << ' ' << item.background << ' ' << item.visible << ' '
        << item.free << ' ' << std::quoted(item.pattern) << ' ' << item.height;
    if (item.text_size != 17 || item.alignment != 0)
      out << ' ' << item.text_size << ' ' << item.alignment;
    out << '\n';
  }
  return out.str();
}
void Preferences::save(const Content &content, const fs::path &path) const {
  if (key(path.extension().string()) != ".omsp")
    throw std::invalid_argument("use the .omsp settings extension");
  write_user_file(content, path, encode(),
                  [](std::string_view line) { return line == signature; });
}
Preferences Preferences::read(const fs::path &path) {
  check_file(path);
  std::ifstream file(path);
  std::string line;
  if (!std::getline(file, line) || trimmed(line) != signature)
    throw std::invalid_argument("unrecognized native settings file");
  Preferences result;
  std::set<std::string> seen;
  int expected = -1;
  while (std::getline(file, line)) {
    std::istringstream in(line);
    std::string name, value, extra;
    if (!(in >> name) || name.starts_with('#'))
      continue;
    if (name == "online" || name == "player-name") {
      if (!seen.insert(name).second || !(in >> std::quoted(value)) ||
          in >> extra)
        throw std::invalid_argument("Invalid network preference");
      if (name == "online") {
        if (value != "0" && value != "1")
          throw std::invalid_argument("Invalid online mode");
        result.values.online = value == "1";
      } else {
        Options::validate_player_name(value);
        result.values.player_name = value;
      }
      continue;
    }
    if (name == "hud-layout") {
      if (expected >= 0 || !(in >> expected) || expected < 0 ||
          expected > hud_limit || in >> extra)
        throw std::invalid_argument("Invalid overlay size");
      result.values.hud.clear();
      continue;
    }
    if (name == "hud-item") {
      HudItem item;
      static constexpr std::array kinds{
          "route", "status",   "gauges", "minimap", "hints", "label",
          "brake", "throttle", "clutch", "rpm",     "fuel"};
      if (expected < 0 ||
          result.values.hud.size() >= static_cast<unsigned>(expected) ||
          !(in >> item.kind >> item.anchor >> item.x >> item.y >> item.scale >>
            item.width >> item.color >> item.background >> item.visible >>
            item.free >> std::quoted(item.pattern)) ||
          std::ranges::find(kinds, item.kind) == kinds.end() ||
          item.anchor < 0 || item.anchor > 8 || item.scale < 40 ||
          item.scale > 250 || item.x < -32768 || item.x > 32768 ||
          item.y < -32768 || item.y > 32768 || item.width < 60 ||
          item.width > 720 || item.color < 0 || item.color > 5 ||
          item.background < 0 || item.background > 100 ||
          item.pattern.size() > 256 ||
          item.pattern.find_first_of("\r\n") != std::string::npos ||
          item.pattern.contains('\0'))
        throw std::invalid_argument("Invalid overlay element");
      (void)from_utf8(
          item.pattern); // Editor caret offsets require valid UTF-8.
      // Legacy records stored a placeholder width for fixed-size panels.
      if (in >> extra) {
        std::istringstream dimension(extra);
        if (!(dimension >> item.height) || dimension >> extra)
          throw std::invalid_argument("Unexpected overlay field");
        if (in >> extra) {
          std::istringstream size(extra);
          if (!(size >> item.text_size) || size >> extra ||
              !(in >> item.alignment) || in >> extra || item.text_size < 10 ||
              item.text_size > 32 || item.alignment < 0 || item.alignment > 2 ||
              hud_group(item.kind))
            throw std::invalid_argument("Invalid overlay text style");
        }
      } else {
        if (hud_group(item.kind))
          item.width = item.default_width();
        item.height = item.default_height();
        if (item.kind == "minimap")
          item.width = item.height = 176;
      }
      if (item.width < item.min_width() || item.height < item.min_height() ||
          item.height > 720)
        throw std::invalid_argument("Invalid overlay dimensions");
      result.values.hud.push_back(std::move(item));
      continue;
    }
    if (!(in >> value) || in >> extra || !seen.insert(name).second)
      throw std::invalid_argument(
          "settings require one unique name and value per line");
    // Validate retired profile rows without overriding the CLI train cap.
    if (name == "trains") {
      const auto limit = number(value);
      if (!(limit >= 0 && limit <= 16 && limit == std::floor(limit)))
        throw std::invalid_argument("invalid legacy train limit");
      continue;
    }
    field(name).set(result.values, number(value));
  }
  if (expected >= 0 &&
      result.values.hud.size() != static_cast<unsigned>(expected))
    throw std::invalid_argument("Incomplete overlay layout");
  if (!file.eof() || seen.empty())
    throw std::invalid_argument("incomplete settings file");
  result.imported = seen.size();
  return result;
}
void Preferences::copy_page(Options &o, Page page) const {
  if (page == Page::Display) {
    o.hud = values.hud;
    o.online = values.online;
    o.player_name = values.player_name;
  }
  for (const auto &f : fields)
    if (f.page == page)
      f.set(o, f.get(values));
}
void Preferences::apply(Options &o, bool respect_cli) const {
  o.hud = values.hud;
  if (!respect_cli || (!o.specified.contains("--online") &&
                       !o.specified.contains("--offline"))) {
    o.online =
        (respect_cli && o.specified.contains("--multiplayer")) || values.online;
  }
  if (!respect_cli || !o.specified.contains("--player-name"))
    o.player_name = values.player_name;
  for (const auto &f : fields)
    if (!respect_cli || !f.explicit_value(o))
      f.set(o, f.get(values));
}

Preferences Preferences::preset(const Content &content, const fs::path &name) {
  const auto path = preset_file(content, name);
  check_file(path);
  std::istringstream in(read_text(path));
  std::map<std::string, std::vector<std::string>> source;
  std::string line, tag;
  while (std::getline(in, line)) {
    if (line.empty() || line.front() == ' ' || line.front() == '\t')
      continue;
    line = trimmed(line);
    if (line.size() > 2 && line.front() == '[' && line.back() == ']') {
      tag = key(line.substr(1, line.size() - 2));
      source[tag].clear();
    } else if (!tag.empty() && !line.empty() && source[tag].size() < 16)
      source[tag].push_back(line);
  }
  if (source.empty())
    throw std::invalid_argument("no options in installed preset");
  Preferences result;
  auto &v = result.values;
  // The absent form of these four presence-only flags has meaning in a
  // complete original profile. Keep conservative defaults for partial files.
  if (source.contains("sound_vol_master")) {
    v.scenery_audio = source.contains("sound_scenery");
    v.traffic_audio = source.contains("sound_ai");
  }
  if (source.contains("wear_lifespan") || source.contains("ticketselling"))
    v.collisions = !source.contains("no_collision");
  for (const auto &[k, values] : source) {
    auto report = [&](std::string text) {
      result.notes.push_back("[" + k + "] " + text);
    };
    auto value = [&](std::size_t i = 0) -> const std::string & {
      if (i >= values.size())
        throw std::invalid_argument("missing value in [" + k + "]");
      return values[i];
    };
    auto assign = [&](std::string_view id, double x, std::string note = {}) {
      const auto &f = field(id);
      const double limited = std::clamp(x, f.minimum, f.maximum);
      if (limited != x)
        note += " (limited to native range)";
      f.set(v, limited);
      report(std::string(id) + " = " + f.display(v) + note);
    };
    if (k == "sound_vol_master")
      assign("volume", number(value()));
    else if (k == "sound_doppler") {
      const auto mode = key(value());
      if (mode != "on" && mode != "off")
        throw std::invalid_argument("invalid Doppler toggle");
      assign("sound-doppler", mode == "on");
    } else if (k == "texfilter" && number(value()) == 3)
      assign("anisotropy", number(value(1)));
    else if (k == "sound_ai")
      assign("traffic-audio", 1);
    else if (k == "sound_scenery")
      assign("scenery-audio", 1);
    else if (k == "shadow_stencil") {
      if (key(value()) != "on" && key(value()) != "off")
        throw std::invalid_argument("invalid shadow toggle");
      assign("shadows", key(value()) == "on", " (native shadows)");
    } else if (k == "performance_realreflexions") {
      const auto mode = key(value());
      if (mode != "off" && mode != "economy" && mode != "full")
        throw std::invalid_argument("invalid mirror mode");
      assign("mirrors", mode != "off");
      assign("mirror-interval", mode == "economy" ? 2 : 1);
    } else if (k == "performance_refltexsize") {
      const auto n = number(value());
      if (n < 0 || n > 30 || std::floor(n) != n)
        throw std::invalid_argument("invalid mirror resolution");
      assign("mirror-size", std::ldexp(1., static_cast<int>(n)));
    } else if (k == "maxfps") {
      const auto cap = number(value());
      assign("max-fps", cap > 0 ? std::max(cap, 5.) : 0);
    } else if (k == "performance_maxobjdist")
      assign("range", number(value()), " (streaming range)");
    else if (k == "maxcomplexity")
      assign("max-complexity", number(value()));
    else if (k == "performance_minobjsize")
      assign("min-object-size", number(value()));
    else if (k == "performance_minobjsizerefl")
      assign("min-mirror-object-size", number(value()));
    else if (k == "wear_lifespan")
      assign("wear", number(value()));
    else if (k == "ticketselling")
      assign("ticket-mode", number(value()));
    else if (k == "aipassfactor")
      assign("passenger-factor", number(value()));
    else if (k == "no_collision")
      assign("collisions", 0);
    else if (k == "aimaxcountparked")
      assign("parking", number(value()) / 100);
    else if (k == "aimaxcountscheduled")
      assign("buses", number(value()), " (road services only)");
    else if (k == "aimaxcountrandom") {
      assign("cars", number(value()), " (nearby moving target)");
      assign("walkers", number(value(1)), " (outdoor walkers only)");
      if (values.size() > 2)
        report("additional traffic classes have no target");
    } else if (k == "smokesystems") {
      assign("particle-limit", number(value()) > 0 ? number(value(1)) : 0,
             " (particle count only)");
    } else {
      // Do not print names, URLs, weather codes or paths stored in the
      // original profile, or pass them through to downstream readers.
      report("skipped");
      ++result.omitted;
      continue;
    }
    ++result.imported;
  }
  return result;
}

bool resolve_preferences(const Content &content, Options &o) {
  if (o.list_presets) {
    std::cout << "preset\tsettings\tunmapped\trange_m\tfps\tmirror_"
                 "size\tcars\twalkers\tbuses\n";
    for (const auto &name : installed_presets(content)) {
      try {
        const auto p = Preferences::preset(content, name);
        const auto &v = p.values;
        std::cout << name.string() << '\t' << p.imported << '\t' << p.omitted
                  << '\t' << v.range << '\t' << v.max_fps << '\t'
                  << v.mirror_size << '\t' << v.cars << '\t' << v.walkers
                  << '\t' << v.buses << '\n';
      } catch (const std::exception &e) {
        std::cerr << name << ": " << e.what() << '\n';
      }
    }
    return true;
  }
  std::optional<Preferences> preference;
  if (!o.preset.empty())
    preference = Preferences::preset(content, o.preset);
  if (!o.settings_file.empty()) {
    if (o.settings_file == "saved")
      o.settings_file = user_folder(content, true, false) / "preferences.omsp";
    preference = Preferences::read(o.settings_file);
  } else if (!preference && !o.headless && !o.hidden && !o.frames &&
             !o.benchmark.samples && !o.benchmark.sweep_seconds &&
             o.resume.empty() && !o.checkpoint && o.load_slot.empty()) {
    // Interactive launches restore the local profile. Fixed workloads and
    // replay retain their explicit settings for reproducibility.
    try {
      const auto saved = user_folder(content, true, false) / "preferences.omsp";
      if (fs::exists(saved))
        preference = Preferences::read(saved);
    } catch (const std::exception &e) {
      std::cerr << "Cannot load local preferences: " << e.what() << '\n';
    }
  }
  if (preference)
    preference->apply(o);
  if (o.inspect_settings) {
    if (preference) {
      std::cout << "settings_mapped=" << preference->imported
                << " settings_skipped=" << preference->omitted << '\n';
      for (const auto &note : preference->notes)
        std::cout << note << '\n';
    }
    std::cout << "Effective native settings\n";
    std::cout << "online=" << o.online << "\nplayer-name=" << o.player_name
              << "\nmultiplayer=" << o.multiplayer << '\n';
    for (const auto &f : fields)
      std::cout << f.name << '=' << f.get(o)
                << (f.explicit_value(o) ? " (command line)" : "") << '\n';
    if (!o.export_settings.empty())
      Preferences::current(o).save(content, o.export_settings);
    return true;
  }
  return false;
}
} // namespace openbus::app
