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
    {"max-fps", "Frame rate",
     "Limit interactive drawing. Zero leaves pacing to the display and "
     "renderer.",
     display, &O::max_fps, 0, 500, 5},
    {"vsync", "VSync",
     "Synchronize presentation with the display refresh. Applies immediately.",
     display, &O::vsync, 0, 1, 1},
    {"mirrors", "Live mirrors",
     "Render the vehicle's mirror cameras when looking through the cab.",
     display, &O::mirrors, 0, 1, 1},
    {"mirror-size", "Maximum mirror resolution",
     "Maximum square mirror target. Larger textures cost more.", display,
     &O::mirror_size, 64, 1024, 1},
    {"mirror-interval", "Mirror update interval",
     "Update each mirror every one to four drawn frames.", display,
     &O::mirror_interval, 1, 4, 1},
    {"mirror-fps", "Mirror FPS limit",
     "Absolute refresh cap per mirror. Zero is unlimited.", display,
     &O::mirror_fps, 0, 500, 1},
    {"dynamic-mirrors", "Dynamic mirror resolution",
     "Reduce mirror resolution when the glass covers fewer pixels.", display,
     &O::dynamic_mirrors, 0, 1, 1},
    {"stagger-mirrors", "Stagger mirror updates",
     "Alternate eligible updates across frames when using a multi-frame "
     "interval.",
     display, &O::stagger_mirrors, 0, 1, 1},
    {"mipmaps", "Texture mipmaps",
     "Generate and sample reduced-resolution texture levels.", display,
     &O::mipmaps, 0, 1, 1},
    {"shadows", "Shadows",
     "Directional shadows and nearby contact patches under vehicles and "
     "people.",
     display, &O::shadows, 0, 1, 1},
    {"particle-limit", "Smoke and spray",
     "Maximum number of particles submitted for drawing. Zero hides them.",
     display, &O::particle_limit, 0, 2048, 100},
    {"volume", "Master volume",
     "Change master output. No sound is opened when starting with --no-audio.",
     sound, &O::volume, 0, 1, .05},
    {"sound-doppler", "Doppler effect",
     "Shift nearby moving vehicle sound pitch with relative speed.", sound,
     &O::sound_doppler, 0, 1, 1},
    {"traffic-audio", "Vehicle sounds",
     "Include nearby road vehicles, buses and trains in the sound mix.", sound,
     &O::traffic_audio, 0, 1, 1},
    {"scenery-audio", "Scenery sounds",
     "Include scripted map emitters such as birds, crossings and public "
     "places.",
     sound, &O::scenery_audio, 0, 1, 1},
    {"ai-script-interval", "Vehicle script rate",
     "Update rate for distant vehicle audio scripts.", sound,
     &O::ai_script_interval, 1, 5, 1},
    {"ai-script-near", "Vehicle script near range",
     "Run nearby vehicle audio at 50 Hz within this range.", sound,
     &O::ai_script_near, 0, 65, 5},
    {"scenery-script-interval", "Scenery script rate",
     "Update rate for distant scenery audio scripts.", sound,
     &O::scenery_script_interval, 1, 5, 1},
    {"scenery-script-near", "Scenery script near range",
     "Run nearby scenery audio at 50 Hz within this range.", sound,
     &O::scenery_script_near, 0, 360, 5},
    {"range", "View distance",
     "Distance for streaming terrain and scenery. Larger values use more "
     "memory.",
     simulation, &O::range, 80, 1200, 50},
    {"min-object-size", "Minimum object size",
     "Fade small objects before culling at their diameter-to-distance ratio.",
     display, &O::min_object_size, 0, .2f, .002},
    {"min-mirror-object-size", "Minimum mirror object size",
     "Fade and cull small reflected objects independently of the main view.",
     display, &O::min_mirror_object_size, 0, .2f, .002},
    {"max-complexity", "Scenery complexity",
     "Show authored scenery up to this level. Level 5 shows everything.",
     display, &O::max_complexity, 0, 5, 1},
    {"mirror-min-pixels", "Mirror pixel culling",
     "Fade towards this reflected pixel diameter, then omit smaller objects.",
     display, &O::mirror_min_pixels, 0, 8, 1},
    {"mirror-range", "Mirror distance",
     "Limit how far you can see in mirrors. Shorter distances reduce rendering "
     "work.",
     display, &O::mirror_range, 0, 1500, 50},
    {"cars", "Road traffic",
     "Target number of moving cars near the player. Requires suitable lanes.",
     simulation, &O::cars, 0, 500, 5},
    {"walkers", "Pedestrians",
     "Target number of walkers on the map. Cabin passengers are separate.",
     simulation, &O::walkers, 0, 500, 5},
    {"buses", "Scheduled buses",
     "Upper limit for road services selected from the active timetable.",
     simulation, &O::buses, 0, 100, 2},
    {"traffic-interval", "Traffic update interval",
     "Choose 50 Hz or 25 Hz with motion interpolation.", simulation,
     &O::traffic_interval, 1, 2, 1},
    {"traffic-model", "Car following",
     "Adaptive cars vary their spacing, braking and reaction time.", simulation,
     &O::adaptive_traffic, 0, 1, 1},
    {"seamless-traffic", "Seamless car spawning",
     "Replenish cars far from the player with cruising speed and safe gaps.",
     simulation, &O::seamless_traffic, 0, 1, 1},
    {"trains", "Train formations",
     "Maximum number of active scheduled formations, including freight.",
     simulation, &O::trains, 0, 16, 1},
    {"parking", "Parked cars",
     "Share of eligible parking positions that should have a vehicle.",
     simulation, &O::parking, 0, 1, .05},
    {"collisions", "Solid contacts",
     "Manual driving sweeps against eligible scenery and traffic. AUTO "
     "bypasses "
     "body contacts. Road surfaces stay active.",
     simulation, &O::collisions, 0, 1, 1},
    {"ticket-mode", "Ticket selling",
     "Easy returns change for you. Advanced requires change. AUTO handles "
     "both.",
     simulation, &O::ticket_mode, 0, 2, 1},
    {"map-demand", "Demand by time",
     "Use this map's passenger density curve when evaluating arrivals.",
     simulation, &O::map_demand, 0, 1, 1},
    {"passenger-factor", "Passenger demand",
     "Percentage of normal demand at stations. The bus capacity stays the "
     "same.",
     simulation, &O::passenger_factor, 0, 500, 10},
    {"wear", "Vehicle lifetime",
     "Controls the wear factor passed to the vehicle's own scripts.",
     simulation, &O::wear_lifespan, 0, 4, 1},
    {"auto-start-bus", "Start new buses",
     "Prepare the engine and driver light for a new journey.", simulation,
     &O::auto_start_bus, 0, 1, 1},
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
     "Let rigid buses steer around tight corners near fixed obstacles. Next "
     "journey.",
     simulation, &O::auto_clearance, 0, 1, 1},
    {"remote-buses", "Show online buses in 3D",
     "Turn off to keep only the minimap markers.", display, &O::remote_buses, 0,
     1, 1},
    {"minimap-3d", "Perspective minimap",
     "Show the road ahead towards the horizon.", display, &O::minimap_3d, 0, 1,
     1},
    {"minimap-buildings", "Minimap buildings",
     "Show simplified blocks for classified buildings in perspective mode.",
     display, &O::minimap_buildings, 0, 1, 1},
    {"baked-minimap", "Top-down roads",
     "Cache roads in a rotating map tile. Edges may look softer. Routes and "
     "stops stay live.",
     display, &O::baked_minimap, 0, 1, 1},
    {"batch-opaque-scenery", "Scenery renderer",
     "Batch opaque geometry. Overlapping equal-depth surfaces may change.",
     display, &O::batch_opaque_scenery, 0, 1, 1},
    {"persistent-commands", "Persistent draws",
     "Reuse identical Vulkan argument ranges between frames.", display,
     &O::persistent_commands, 0, 1, 1},
    {"spatial-culling", "Map hierarchy",
     "Reject groups of static objects outside the main view.", display,
     &O::spatial_culling, 0, 1, 1},
    {"ordered-instances", "Ordered instances",
     "Instance adjacent opaque road and scenery parts in source order.",
     display, &O::ordered_instances, 0, 1, 1},
    {"mirror-hierarchy", "Mirror hierarchy",
     "Share the map hierarchy across independent mirror views.", display,
     &O::mirror_hierarchy, 0, 1, 1},
    {"gpu-commands", "GPU draw assembly",
     "Generate indexed draws with Vulkan compute on supported hardware.",
     display, &O::gpu_commands, 0, 1, 1},
    {"tile-lookahead", "Extended streaming",
     "Prepare tiles 192 m ahead and refresh lighting near changed tiles.",
     display, &O::tile_lookahead, 0, 1, 1},
    {"terrain-cache", "Terrain cache",
     "Cache compiled ground vertices on disk for future tile loads.", display,
     &O::terrain_cache, 0, 1, 1},
    {"traffic-bounds", "Traffic bounds",
     "Tighten scheduled vehicle searches while retaining exact contact tests.",
     display, &O::traffic_bounds, 0, 1, 1},
    {"static-occlusion", "Scenery occlusion",
     "Use nearby solid walls to skip hidden scenery. Performance varies by "
     "map.",
     display, &O::static_occlusion, 0, 1, 1},
    {"anisotropy", "Anisotropic filtering",
     "Maximum texture anisotropy, limited by the GPU. 1 uses trilinear "
     "filtering.",
     display, &O::anisotropy, 1, 16, 1},
    {"scenery-lod", "Scenery level of detail",
     "Simplify eligible distant rigid scenery with meshoptimizer. Vanilla "
     "preserves authored geometry. Requires optional meshoptimizer support.",
     display, &O::scenery_lod, 0, 3, 1},
    {"render-scale", "World render scale",
     "Scale world resolution. Above 100% provides supersampling; UI stays "
     "native.",
     display, &O::render_scale, 50, 200, 10},
    {"panini", "Panini projection",
     "Compress wide-angle edge stretching. Preserves horizontal field of view. "
     "Vanilla at 0%.",
     display, &O::panini, 0, 1, .1},
    {"panini-squeeze", "Panini vertical squeeze",
     "Reduce vertical cropping of the dashboard and curved horizontal lines. "
     "100% retains original vertical framing.",
     display, &O::panini_squeeze, 0, 1, .1},
    {"supersampling", "Anti-aliasing",
     "Render with twice the selected world resolution (up to 200%) and resolve "
     "to native pixels.",
     display, &O::supersampling, 0, 1, 1},
    {"edge-aa", "Spatial edge smoothing",
     "Apply a screen-space edge filter to the world before composing native "
     "UI.",
     display, &O::edge_aa, 0, 1, 1},
    {"temporal-upscaler", "Temporal upscaler",
     "Optional Vulkan SDKs; quality follows render scale. Falls back when "
     "unavailable.",
     display, &O::temporal_upscaler, 0, 3, 1},
    {"frame-generation", "Frame generation",
     "Optional vendor frame interpolation with native UI composition; requires "
     "supported SDK and device.",
     display, &O::frame_generation, 0, 2, 1},
    {"motion-vectors", "Motion vector debug",
     "Visualize previous-frame pixel displacement and invalid history.",
     display, &O::motion_vectors, 0, 1, 1},
    {"fsr1", "Spatial upscaler",
     "AMD FSR 1 (EASU + RCAS) for effective world scales below 100%. Replaces "
     "linear resolve and edge smoothing.",
     display, &O::fsr1, 0, 1, 1},
    {"cascades", "Cascaded shadows",
     "Two nested directional shadow maps with a blended transition.", display,
     &O::cascades, 0, 1, 1},
    {"cascade-extent", "Near cascade radius (m)",
     "Smaller radii increase nearby shadow detail.", display,
     &O::cascade_extent, 8, 48, 2},
    {"smaa", "SMAA 1x", "Reference subpixel morphological antialiasing.",
     display, &O::smaa, 0, 1, 1},
    {"smaa-threshold", "SMAA edge threshold",
     "Lower values detect weaker edges.", display, &O::smaa_threshold, .05, .25,
     .025},
    {"smaa-steps", "SMAA search steps",
     "Maximum horizontal and vertical pattern search steps.", display,
     &O::smaa_steps, 4, 32, 4},
    {"taa", "Temporal AA history",
     "Jittered world samples with motion reprojection. Zero disables.", display,
     &O::taa, 0, .95, .05},
    {"ao", "Ambient occlusion",
     "Screen-space contact occlusion. Zero disables.", display, &O::ao, 0, 1,
     .05},
    {"ao-radius", "AO radius (m)", "Occlusion sampling radius in metres.",
     display, &O::ao_radius, .25, 5, .25},
    {"screen-wetness", "Screen-space wetness",
     "Ray-marched reflections on wet ground. Zero disables.", display,
     &O::screen_wetness, 0, 1, .05},
    {"reflection-range", "Reflection range (m)",
     "Maximum screen-space ray length.", display, &O::reflection_range, 4, 40,
     2},
    {"gi", "Screen-space GI",
     "Dynamic nearby diffuse colour bounce. Zero disables.", display, &O::gi, 0,
     1, .05},
    {"gi-radius", "GI radius (m)", "Diffuse bounce sampling radius in metres.",
     display, &O::gi_radius, .5, 8, .5},
    {"auto-exposure", "Auto exposure",
     "Adapt to metered scene luminance. Zero disables.", display,
     &O::auto_exposure, 0, 1, .05},
    {"exposure-speed", "Exposure speed", "Adaptation rate per second.", display,
     &O::exposure_speed, .25, 4, .25},
    {"hdr", "HDR tone mapping",
     "Floating-point world colour and filmic SDR output. Spatial resolve.",
     display, &O::hdr, 0, 1, 1},
    {"exposure", "HDR exposure (EV)", "Manual exposure compensation in stops.",
     display, &O::exposure, -4, 4, .25},
    {"bloom", "Bloom strength", "Highlight diffusion. Zero disables bloom.",
     display, &O::bloom, 0, 1, .05},
    {"bloom-threshold", "Bloom threshold", "Linear highlight threshold.",
     display, &O::bloom_threshold, 0, 4, .1},
    {"bloom-radius", "Bloom radius (px)", "Radius in world render pixels.",
     display, &O::bloom_radius, 1, 16, 1},
    {"surface-wetness", "Surface wetness",
     "Weather-driven ground darkening and water sheen. Zero disables.", display,
     &O::wetness, 0, 1, .05},
    {"scattering", "Atmospheric scattering",
     "Directional molecular and aerosol light scattering. Zero disables.",
     display, &O::scattering, 0, 1, .05},
    {"height-fog", "Height fog",
     "Density of analytically integrated ground fog. Zero disables.", display,
     &O::height_fog, 0, 1, .05},
    {"fog-height", "Fog height (m)", "Vertical density scale in metres.",
     display, &O::fog_height, 5, 100, 5},
    {"snow-effect", "Enhanced snowfall",
     "Variable flake size and turbulence. Zero disables.", display,
     &O::snow_effect, 0, 1, .05},
    {"snow-size", "Snowflake size", "Size multiplier for enhanced snowfall.",
     display, &O::snow_size, .5, 2, .1},
    {"route-markers", "Route help arrows",
     "Display the map's authored route guidance arrows.", display,
     &O::route_markers, 0, 1, 1},
    {"speed-units", "Speed units", "Auto uses authored spline speed limits.",
     display, &O::speed_units, 0, 2, 1},
    {"free-camera-speed", "Free camera speed",
     "Travel speed in metres per second. Hold Shift to fly faster.", display,
     &O::free_camera_speed, 1, 50, 1},
    {"camera-transition", "Interior camera transition",
     "Smoothly move between cab and passenger viewpoints. Vanilla snaps "
     "instantly.",
     display, &O::camera_transition_ms, 0, 1000, 100},
    {"driving-aids", "Driving overlay", "Show the driving overlay on startup.",
     display, &O::driving_aids, 0, 1, 1},
    {"hud-avoid-mirrors", "Avoid mirrors",
     "Move overlay elements away from visible cab mirrors.", display,
     &O::hud_avoid_mirrors, 0, 1, 1},
    {"hud-padding-x", "Horizontal padding",
     "Inset left and right anchors in screen pixels.", display,
     &O::hud_padding_x, 0, 4096, 16},
    {"hud-padding-y", "Vertical padding",
     "Inset top and bottom anchors in screen pixels.", display,
     &O::hud_padding_y, 0, 2160, 8},
    {"ui-scale", "Interface scale",
     "Adjust menu and HUD size within the available screen area.", display,
     &O::ui_scale, 75, 150, 5},
    {"player-driver", "Show player driver",
     "Show the driver of your bus outside the cab.", display,
     &O::player_driver, 0, 1, 1},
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
  if (!std::isfinite(value) || value < minimum || value > maximum ||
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
      (name == "cars" || name == "walkers" || name == "buses" ||
       name == "trains"))
    return true;
  return o.specified.contains("--" + std::string(name)) ||
         o.specified.contains("--no-" + std::string(name));
}
void Preference::change(Options &o, int direction) const {
  double next = get(o);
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
  if (name == "speed-units")
    return o.speed_units == 1 ? "mph" : o.speed_units == 2 ? "km/h" : "Auto";
  if (name == "free-camera-speed")
    return std::to_string(o.free_camera_speed) + " m/s";
  if (name == "camera-transition")
    return o.camera_transition_ms
               ? std::to_string(o.camera_transition_ms) + " ms"
               : "Vanilla";
  if (name == "panini")
    return o.panini == 0 ? "Vanilla"
                         : std::to_string(std::lround(o.panini * 100)) + " %";
  if (name == "panini-squeeze")
    return std::to_string(std::lround(o.panini_squeeze * 100)) + " %";
  if (name == "supersampling")
    return o.supersampling ? "2x SSAA" : "Vanilla";
  if (name == "frame-generation") {
    constexpr std::array names{"Off", "AMD FSR 3", "NVIDIA DLSS"};
    return names.at(static_cast<std::size_t>(o.frame_generation));
  }
  if (name == "temporal-upscaler") {
    constexpr std::array names{"Vanilla", "NVIDIA DLSS", "AMD FSR 3",
                               "Intel XeSS"};
    return names.at(static_cast<std::size_t>(o.temporal_upscaler));
  }
  if (name == "fsr1")
    return o.fsr1 ? "AMD FSR 1" : "Linear / Vanilla";
  if (name == "baked-minimap")
    return o.baked_minimap ? "Baked" : "Vanilla";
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
    // Older readers reject unknown names. An absent response is Vanilla.
    if ((f.driving_response() || f.name == "junction-grades" ||
         f.name == "auto-clearance") &&
        value == 0)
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
