#include "benchmark.hpp"
#include "input/profile.hpp"
#include "log.hpp"
#include "multiplayer.hpp"
#include "platform/platform.hpp"
#include "ui_scale.hpp"
#ifdef OPENBUS_DESKTOP
#include "platform/steam.hpp"
#endif
#include "session.hpp"
#include "user_files.hpp"
#ifdef OPENBUS_DESKTOP
#include "input/devices.hpp"
#endif
#include "driver_cards.hpp"
#include "interface.hpp"
#include "journey.hpp"
#include "render/plan.hpp"
#include "route_audit.hpp"
#include "save_slots.hpp"
#include "scene_report.hpp"
#include "setup.hpp"

#include <iostream>

namespace openbus::app {
int desktop(Options);

namespace {
void inspect_scene(Journey &journey) {
  auto &sim = journey.sim;
  Presentation scene(sim);
  auto frame = scene.build(sim.options.width, sim.options.height);
  render::Planner planner;
  const auto &plan = planner.prepare(frame);
  const auto stats = plan.stats();
  if (sim.options.menu)
    Setup(sim.content, sim.options).draw(frame);
  else {
    Interface ui(sim);
    ui.last = stats;
    ui.autodrive = journey.automatic;
    ui.driver_status = journey.driver.status();
    ui.draw(frame, sim, scene);
  }
  const auto report = render::inspect(frame, plan);
  write_scene_report(sim, scene, frame);
  scene.report_actors(std::cout);
  if (sim.options.hidden_layers.any())
    std::cout << "hidden_layers="
              << render::layer_names(sim.options.hidden_layers) << '\n';
  std::cout << "frame_check=passed viewport=" << frame.width << "x"
            << frame.height << " draws=" << frame.draws.size()
            << " visible=" << stats.visible << " culled=" << stats.culled
            << " draw_calls=" << stats.calls << " triangles=" << stats.triangles
            << " opaque=" << plan.main.opaque.size()
            << " transparent=" << plan.main.transparent.size()
            << " shadow_calls=" << plan.casters.size()
            << " shadow_triangles=" << report.shadow_triangles
            << " mirrors=" << stats.mirrors
            << " mirror_calls=" << report.mirror_calls
            << " mirror_triangles=" << stats.mirror_triangles << '\n'
            << "unique_meshes=" << report.meshes
            << " primitives=" << report.primitives
            << " vertices=" << report.vertices << " indices=" << report.indices
            << " mesh_bytes=" << report.mesh_bytes
            << " generated_images=" << report.images
            << " image_bytes=" << report.image_bytes
            << " external_textures=" << report.external_textures
            << " overlays=" << frame.ui.items.size()
            << " lights=" << frame.lights.size()
            << " flares=" << frame.flares.size()
            << " particles=" << frame.particles.size()
            << " night_surfaces=" << report.night_surfaces
            << " contact_shadows=" << frame.contacts.size()
            << " vehicle_substitute=" << scene.substitute()
            << " vehicle_body=" << scene.body_source()
            << " interactions=" << scene.interaction_count()
            << " service_models=" << scene.service_count()
            << " service_substitutes=" << scene.service_substitutes()
            << " rail_models=" << scene.rail_models()
            << " rail_substitutes=" << scene.rail_substitutes() << '\n';
}

void benchmark_scene(Journey &journey) {
  auto &sim = journey.sim;
  const auto &o = sim.options;
  Presentation scene(sim);
  Interface ui(sim);
  ui.autodrive = journey.automatic;
  std::optional<Setup> menu;
  if (o.menu)
    menu.emplace(sim.content, o);
  render::Planner planner;
  render::MirrorScheduler mirrors;
  Benchmark run(o.benchmark, "CPU planner");
  run.run([&](Benchmark *bench) {
    const auto [steps, fraction] = run.advance();
    if (!ui.frozen())
      for (int n = 0; n < steps; ++n)
        journey.step(ui.autodrive);
    ui.driver_status = ui.autodrive ? journey.driver.status() : "";
    if (bench)
      bench->simulated(sim.frame);
    auto &frame =
        scene.build_reused(o.width, o.height, ui.frozen() ? 1.f : fraction);
    if (bench)
      bench->built();
    if (menu)
      menu->draw(frame);
    else
      ui.draw(frame, sim, scene);
    if (bench)
      bench->prepared(frame);
    ui.last = planner.prepare(frame, mirrors.select(frame)).stats();
    if (bench)
      bench->rendered(ui.last);
  });
  run.report(sim.content);
}

bool parked(const Session &s) {
  const auto &bus = s.state();
  return s.route.complete && bus.parking_brake &&
         bus.gear == vehicle::Gear::Neutral && std::abs(bus.speed) < .02f &&
         bus.door_front < .05f && bus.door_rear < .05f;
}

bool passed(const Session &s) {
  return parked(s) && s.completed_itinerary() && !s.route.onboard &&
         s.route.boarded + (s.resets ? 0 : s.initial_load) ==
             s.route.alighted &&
         !s.missing_surface_ticks && !s.impacts &&
         s.bus->machine().unhandled.empty();
}
} // namespace

int run(Options options) {
  if (!options.help && !options.export_map.empty()) {
    const Content content(options.root.empty() ? discover_game()
                                               : options.root);
    prepare_timetable(content, options);
    load_project(content, options,
                 !options.specified.contains("--map") &&
                     options.timetable_project.empty());
    export_network_map(content, options);
    return 0;
  }
  if (!options.help && options.list_layers) {
    std::cout << "key\tlayer\tdescription\n";
    for (const auto &item : render::layers)
      std::cout << item.key << '\t' << item.label << '\t' << item.description
                << '\n';
    return 0;
  }
  if (!options.help && !options.check_controls.empty()) {
    if (options.check_controls == "omsi") {
      const Content content(options.root.empty() ? discover_game()
                                                 : options.root);
      auto imported =
          input::load_omsi_keyboard(content.find("Inputs/keyboard.cfg"));
      auto profile = input::Profile::defaults();
      profile.keys = std::move(imported.keys);
      std::cout << profile.encode();
      for (const auto &entry : imported.skipped)
        std::cerr << "OMSI keyboard skipped: " << entry << '\n';
    } else
      std::cout << input::Profile::load(options.check_controls).encode();
    return 0;
  }
  if (!options.help && (options.list_inputs || options.monitor_inputs)) {
#ifdef OPENBUS_DESKTOP
    if (options.controls.empty()) {
      auto path = default_config_file("controls.conf");
      if (fs::is_regular_file(path))
        options.controls = path;
    }
    if (options.controls == "omsi") {
      const Content content(options.root.empty() ? discover_game()
                                                 : options.root);
      auto profile = input::Profile::defaults();
      profile.keys =
          input::desktop_omsi_keyboard(content.find("Inputs/keyboard.cfg"))
              .keys;
      return input::list_devices(
          std::move(profile),
          options.monitor_inputs
              ? (options.explicit_frames ? options.frames : 500)
              : 0);
    }
    return input::list_devices(
        options.controls, options.monitor_inputs
                              ? (options.explicit_frames ? options.frames : 500)
                              : 0);
#else
    throw std::runtime_error(
        "input enumeration requires OPENBUS_BUILD_DESKTOP=ON");
#endif
  }
  if (!options.help && resolve_cards(options))
    return 0;
  if (!options.help && resolve_slots(options))
    return 0;
  if (!options.resume.empty() && !options.help)
    prepare_resume(options);
  else if (inspect_or_prepare(options))
    return 0;
  if (!options.headless) {
#ifdef OPENBUS_DESKTOP
    // Ordinary desktop drives retain a diagnostic file in the user state
    // folder.
    if (options.diagnostic_log.empty() && !options.hidden && !options.frames &&
        !options.benchmark.samples && !options.benchmark.sweep_seconds) {
      try {
        const Content content(options.root.empty() ? discover_game()
                                                   : options.root);
        const auto stamp =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch())
                .count();
        const auto path = user_folder(content, false, true) /
                          ("openbus-" + std::to_string(stamp) + ".log");
        verify_output(content, path);
        log::sink().open_file(path);
        log::write(log::Level::Info, "application",
                   "Desktop diagnostic log " + platform::utf8(path));
      } catch (const std::exception &ex) {
        log::write(log::Level::Warn, "logging", ex.what());
      }
    }
    platform::SteamSession steam;
    return desktop(std::move(options));
#else
    throw std::runtime_error("this build is simulation-only, use --headless or "
                             "rebuild with OPENBUS_BUILD_DESKTOP=ON");
#endif
  }
  set_interface_scale(options.ui_scale);
  Journey journey(std::move(options));
  auto &sim = journey.sim;
  if (sim.options.benchmark.samples) {
    benchmark_scene(journey);
    if (sim.options.inspect_frame)
      inspect_scene(journey);
    journey.finish();
    return 0;
  }
  const bool until_parked = journey.automatic && !sim.options.explicit_frames;
  std::optional<RouteAudit> audit;
  if (!sim.options.route_audit.empty())
    audit.emplace(sim);
  auto last_distance = sim.state().distance;
  int last_move = sim.frame;
  auto last_boarded = sim.route.boarded, last_alighted = sim.route.alighted;
  auto frames = sim.options.frames;
  if (until_parked && frames > 0 && sim.options.trip_count > 1)
    frames =
        std::min(20000000, frames * static_cast<int>(sim.options.trip_count));
  const auto end = sim.frame + frames;
  std::string_view end_reason = "frame_limit";
  const bool frozen =
      (sim.options.inspect_frame && sim.options.reading_lesson) ||
      sim.options.menu ||
      (sim.options.sheet != Sheet::None &&
       sim.options.sheet != Sheet::Climate &&
       sim.options.sheet != Sheet::Doors);
  while (sim.frame < end && !frozen) {
    journey.step(journey.automatic);
    if (audit)
      audit->observe(sim, journey.automatic);
    if (!until_parked)
      continue;
    if (parked(sim) || sim.route.stands.size() < 2) {
      end_reason = parked(sim) ? "parked" : "no_route";
      break;
    }
    if (sim.route.layover > 0 || sim.state().distance - last_distance > 1 ||
        sim.route.boarded != last_boarded ||
        sim.route.alighted != last_alighted) {
      last_move = sim.frame;
      last_distance = sim.state().distance;
      last_boarded = sim.route.boarded;
      last_alighted = sim.route.alighted;
    }
    // A broken guide or an incompatible door script must not keep a
    // validator waiting indefinitely. Fixed-length runs always finish.
    if (sim.frame - last_move > 9000) {
      end_reason = "stalled";
      log::write(log::Level::Warn, "autodrive",
                 "No movement for 180 simulated seconds near stop " +
                     std::to_string(sim.route.index));
      break;
    }
  }
  if (journey.automatic)
    std::cout << "driver=" << journey.driver.status()
              << " completed=" << sim.route.complete
              << " expected_stops=" << sim.expected_stops()
              << " parked=" << parked(sim) << '\n';
  if (sim.options.inspect_frame)
    inspect_scene(journey);
  if (audit)
    audit->write(sim, journey.automatic ? journey.driver.status() : "manual",
                 parked(sim), frozen ? "frozen" : end_reason);
  journey.finish();
  if (sim.options.verify_trip) {
    std::cout << "trip_verification=" << (passed(sim) ? "passed" : "failed")
              << '\n';
    if (!passed(sim))
      return 2;
  }
  return 0;
}
} // namespace openbus::app

int main(int argc, char **argv) try {
  openbus::platform::Arguments arguments(argc, argv);
  std::vector<std::string_view> args(argv + 1, argv + argc);
#ifdef OPENBUS_DESKTOP
  if (args.empty())
    args.emplace_back("--menu");
#endif
  if (!args.empty() && args.front() == "--compare-frames") {
    if (args.size() != 3)
      throw std::invalid_argument(
          "--compare-frames requires exactly two CSV files");
    return openbus::app::Benchmark::compare(openbus::platform::path(args[1]),
                                            openbus::platform::path(args[2]));
  }
  auto options = openbus::app::Options::parse(args);
  using namespace openbus;
  const auto level =
      (options.log_level == "DEBUG" ||
       (options.verbose && !options.specified.contains("--log-level")))
          ? log::Level::Debug
      : options.log_level == "WARN"  ? log::Level::Warn
      : options.log_level == "ERROR" ? log::Level::Error
                                     : log::Level::Info;
  if (!options.diagnostic_log.empty()) {
    if (options.root.empty())
      options.root = app::discover_game();
    app::verify_output(Content(options.root), options.diagnostic_log);
  }
  log::sink().set_level(level);
  log::sink().open_file(options.diagnostic_log);
  log::write(log::Level::Info, "application", "OpenBus starting");
  log::write(log::Level::Debug, "application",
             options.headless ? "Headless mode" : "Desktop mode");
  const int status = app::run(std::move(options));
  log::write(status ? log::Level::Error : log::Level::Info, "application",
             "OpenBus exit status " + std::to_string(status));
  return status;
} catch (const std::exception &ex) {
  openbus::log::write(openbus::log::Level::Error, "application",
                      std::string("omsi-native: ") + ex.what());
  return 1;
}
