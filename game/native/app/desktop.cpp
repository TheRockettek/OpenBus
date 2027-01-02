#include "audio/audio.hpp"
#include "benchmark.hpp"
#include "canvas.hpp"
#include "log.hpp"
#ifdef OPENBUS_IMGUI
#include "debug_view.hpp"
#endif
#include "input.hpp"
#include "journey.hpp"
#include "platform/frame_thread.hpp"
#include "platform/platform.hpp"
#include "platform/trace_frame.hpp"
#include "render/backend.hpp"
#include "render/capture.hpp"
#include "scene_report.hpp"
#include "setup.hpp"
#include "user_files.hpp"
#include "vehicle/feedback/wheel.hpp"

#include <atomic>
#include <future>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <numeric>
#include <sstream>

namespace openbus::app {
namespace {
struct SDL {
  SDL() {
    if (!SDL_Init(SDL_INIT_VIDEO))
      throw std::runtime_error(SDL_GetError());
    SDL_InitSubSystem(SDL_INIT_GAMEPAD);
  }
  ~SDL() { SDL_Quit(); }
};
using Window = std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)>;

// A tile can contain many purely visual placements. Resolve the much
// smaller set of sound objects only when the streaming set changes.
// Signal state and listener height can change every frame.
struct SceneryAudio {
  struct Light {
    std::size_t emitter;
    std::uint32_t parent;
    int index;
  };
  struct LightMode {
    std::uint32_t placement;
    int mode;
  };
  std::vector<audio::Emitter> emitters;
  std::vector<LightMode> lighting;
  std::vector<Light> signals;
  std::optional<std::size_t> revision;

  void attach(audio::Scene &scene, audio::Player &sound, const Session &sim,
              Point3 camera, const render::Environment &env) {
    const auto &land = sim.landscape;
    if (!sim.options.scenery_audio) {
      if (auto ground = land.sample(camera.x, camera.z))
        scene.listener_height = std::max(0.f, camera.y - ground->elevation);
      return;
    }
    if (revision != land.revision) {
      emitters.clear();
      signals.clear();
      lighting.clear();
      const auto policy = sim.options.strict_scripts ? ScriptPolicy::Strict
                                                     : ScriptPolicy::Installed;
      for (const auto &[tile, r] : land.loaded) {
        const auto origin = Mat4::translation(r.origin);
        // Repeated scenery pieces can share an object ID. Their indices
        // in the loaded tile distinguish the individual voices.
        const auto &objects = r.tile.objects;
        for (std::size_t i = 0; i < objects.size(); ++i) {
          const auto &obj = objects[i];
          if (!obj.sound || obj.file.empty())
            continue;
          const auto profile = sound.ambience(obj.file, policy);
          if (!profile)
            continue;
          const auto id = (static_cast<std::uint64_t>(tile) << 32) | (i + 1);
          if (obj.signal >= 0)
            signals.push_back(
                {emitters.size(), obj.variable_parent, obj.signal});
          emitters.push_back({id, origin * obj.transform, profile});
          lighting.push_back({obj.id, sound.ambience_mode(profile)});
        }
      }
      revision = land.revision;
    }
    for (const auto &signal : signals)
      emitters[signal.emitter].signal =
          land.traffic.aspect(signal.parent, signal.index);
    for (std::size_t i = 0; i < emitters.size(); ++i) {
      const auto [placement, mode] = lighting[i];
      emitters[i].in_use = env.in_use(mode, placement);
      emitters[i].night = env.night_factor(mode, placement);
    }
    scene.emitters = emitters;
    if (auto ground = land.sample(camera.x, camera.z))
      scene.listener_height = std::max(0.f, camera.y - ground->elevation);
  }
};

bool setup_event(Setup &chooser, const SDL_Event &e, SDL_Window *window,
                 std::optional<Options> &request, bool &quit) {
  bool cancelled = false;
  auto cancel = [&] { cancelled = !chooser.leave_page(); };
  if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
    quit = true;
  else if (e.type == SDL_EVENT_KEY_DOWN) {
    const auto k = e.key.scancode;
    if (k == SDL_SCANCODE_ESCAPE || k == SDL_SCANCODE_F10)
      cancel();
    else if (k == SDL_SCANCODE_LEFTBRACKET)
      chooser.vehicle(-1);
    else if (k == SDL_SCANCODE_RIGHTBRACKET)
      chooser.vehicle(1);
    else if (k == SDL_SCANCODE_PAGEUP)
      chooser.page(-1);
    else if (k == SDL_SCANCODE_PAGEDOWN)
      chooser.page(1);
    else if (k == SDL_SCANCODE_UP || k == SDL_SCANCODE_W)
      chooser.move(-1);
    else if (k == SDL_SCANCODE_DOWN || k == SDL_SCANCODE_S)
      chooser.move(1);
    else if (k == SDL_SCANCODE_TAB)
      chooser.tab((e.key.mod & SDL_KMOD_SHIFT) ? -1 : 1);
    else if (k >= SDL_SCANCODE_1 && k <= SDL_SCANCODE_9)
      chooser.digit(k - SDL_SCANCODE_1 + 1);
    else if (k >= SDL_SCANCODE_KP_1 && k <= SDL_SCANCODE_KP_9)
      chooser.digit(k - SDL_SCANCODE_KP_1 + 1);
    else if (k == SDL_SCANCODE_0 || k == SDL_SCANCODE_KP_0)
      chooser.digit(0);
    else if (k == SDL_SCANCODE_LEFT || k == SDL_SCANCODE_A)
      chooser.change(-1);
    else if (k == SDL_SCANCODE_RIGHT || k == SDL_SCANCODE_D)
      chooser.change(1);
    else if (k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_KP_ENTER)
      request = chooser.accept();
  } else if (e.type == SDL_EVENT_MOUSE_MOTION ||
             (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
              e.button.button == SDL_BUTTON_LEFT)) {
    int w = 0, h = 0;
    if (SDL_GetWindowSizeInPixels(window, &w, &h)) {
      const auto density = SDL_GetWindowPixelDensity(window);
      if (e.type == SDL_EVENT_MOUSE_MOTION)
        chooser.hover(e.motion.x * density, e.motion.y * density, w, h);
      else if (chooser.click(e.button.x * density, e.button.y * density, w, h))
        request = chooser.accept();
    }
  } else if (e.type == SDL_EVENT_MOUSE_BUTTON_UP ||
             e.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
    chooser.release_map();
  } else if (e.type == SDL_EVENT_MOUSE_WHEEL) {
    int w = 0, h = 0;
    if (SDL_GetWindowSizeInPixels(window, &w, &h)) {
      const auto density = SDL_GetWindowPixelDensity(window);
      chooser.zoom(e.wheel.y, e.wheel.mouse_x * density,
                   e.wheel.mouse_y * density, w, h);
    }
  } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
    switch (e.gbutton.button) {
    case SDL_GAMEPAD_BUTTON_SOUTH:
      request = chooser.accept();
      break;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
      chooser.page(-1);
      break;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
      chooser.page(1);
      break;
    case SDL_GAMEPAD_BUTTON_EAST:
    case SDL_GAMEPAD_BUTTON_START:
      cancel();
      break;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
      chooser.change(-1);
      break;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
      chooser.change(1);
      break;
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
      chooser.move(-1);
      break;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
      chooser.move(1);
      break;
    default:
      break;
    }
  }
  return cancelled;
}

void sync_name_input(SDL_Window *window, bool before,
                     const SettingsPanel &panel) {
  if (before != panel.editing_name()) {
    if (before)
      SDL_StopTextInput(window);
    else
      SDL_StartTextInput(window);
  }
}

void settings_event(SettingsPanel &panel, const MenuContext &context,
                    SDL_Window *window, const SDL_Event &e) {
  if (hud_editor_event(panel, context, window, e))
    return;
  using K = SettingsPanel::Key;
  auto press = [&](K key) { panel.action(context, key); };
  if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
      e.button.button == SDL_BUTTON_LEFT) {
    int w = 0, h = 0;
    if (SDL_GetWindowSizeInPixels(window, &w, &h)) {
      const auto density = SDL_GetWindowPixelDensity(window);
      panel.pointer(context, e.button.x * density, e.button.y * density, w, h,
                    true);
    }
  } else if (e.type == SDL_EVENT_MOUSE_WHEEL)
    press(e.wheel.y > 0 ? K::Up : K::Down);
  else if (e.type == SDL_EVENT_KEY_DOWN) {
    if (e.key.mod & SDL_KMOD_CTRL) {
      if (e.key.scancode == SDL_SCANCODE_S)
        press(K::Save);
      else if (e.key.scancode == SDL_SCANCODE_L)
        press(K::Load);
      return;
    }
    switch (e.key.scancode) {
    case SDL_SCANCODE_ESCAPE:
      press(K::Cancel);
      break;
    case SDL_SCANCODE_LEFT:
      press(K::Left);
      break;
    case SDL_SCANCODE_RIGHT:
      press(K::Right);
      break;
    case SDL_SCANCODE_UP:
      press(K::Up);
      break;
    case SDL_SCANCODE_DOWN:
      press(K::Down);
      break;
    case SDL_SCANCODE_HOME:
      press(K::Defaults);
      break;
    case SDL_SCANCODE_LEFTBRACKET:
      press(K::PrevPreset);
      break;
    case SDL_SCANCODE_RIGHTBRACKET:
      press(K::NextPreset);
      break;
    case SDL_SCANCODE_PAGEUP:
      press(K::Previous);
      break;
    case SDL_SCANCODE_PAGEDOWN:
    case SDL_SCANCODE_TAB:
      press(K::Next);
      break;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
      press(K::Confirm);
      break;
    default:
      break;
    }
  } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
    switch (e.gbutton.button) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
      press(K::Up);
      break;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
      press(K::Down);
      break;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
      press(K::Left);
      break;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
      press(K::Right);
      break;
    case SDL_GAMEPAD_BUTTON_SOUTH:
      press(K::Confirm);
      break;
    case SDL_GAMEPAD_BUTTON_EAST:
    case SDL_GAMEPAD_BUTTON_START:
      press(K::Cancel);
      break;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
      press(K::Previous);
      break;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
      press(K::Next);
      break;
    default:
      break;
    }
  }
}

// Ignore controller-axis chatter and other events that do not update menus.
bool menu_redraw(const SDL_Event &e) {
  switch (e.type) {
  case SDL_EVENT_KEY_DOWN:
  case SDL_EVENT_KEY_UP:
  case SDL_EVENT_TEXT_INPUT:
  case SDL_EVENT_MOUSE_MOTION:
  case SDL_EVENT_MOUSE_BUTTON_DOWN:
  case SDL_EVENT_MOUSE_BUTTON_UP:
  case SDL_EVENT_MOUSE_WHEEL:
  case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
  case SDL_EVENT_GAMEPAD_BUTTON_UP:
  case SDL_EVENT_GAMEPAD_ADDED:
  case SDL_EVENT_GAMEPAD_REMOVED:
  case SDL_EVENT_JOYSTICK_ADDED:
  case SDL_EVENT_JOYSTICK_REMOVED:
  case SDL_EVENT_JOYSTICK_BUTTON_UP:
  case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
  case SDL_EVENT_DROP_FILE:
  case SDL_EVENT_WINDOW_EXPOSED:
  case SDL_EVENT_WINDOW_RESIZED:
  case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
  case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
  case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
  case SDL_EVENT_WINDOW_RESTORED:
  case SDL_EVENT_WINDOW_SHOWN:
  case SDL_EVENT_WINDOW_FOCUS_GAINED:
  case SDL_EVENT_WINDOW_FOCUS_LOST:
  case SDL_EVENT_WINDOW_MOUSE_LEAVE:
  case SDL_EVENT_WINDOW_MOUSE_ENTER:
    return true;
  default:
    return false;
  }
}

// One independently owned journey. An invalid replacement can be discarded
// while the current drive, audio device and camera remain available.
struct PreparedRide {
  std::unique_ptr<Journey> journey;
  std::unique_ptr<Presentation> scene;
};

PreparedRide prepare_ride(const Options &options, const Progress &progress,
                          bool validate) {
  const auto prepare = [&](const Progress &loading) {
    PreparedRide result;
    result.journey = std::make_unique<Journey>(options, loading);
    loading("Preparing scene", .90f);
    result.scene = std::make_unique<Presentation>(result.journey->sim);
    if (validate) {
      loading("Preparing initial view", .94f);
      result.scene->build(800, 600);
    }
    loading("Starting journey", .98f);
    return result;
  };
  if (options.hidden)
    return prepare(progress);
  std::mutex mutex;
  std::string phase = "Opening map";
  float fraction = 0;
  std::atomic_bool cancelled = false;
  // Only CPU-side journey preparation runs here. SDL event handling, input,
  // graphics and audio creation remain on the desktop thread.
  auto pending = std::async(std::launch::async, [&] {
    return prepare([&](std::string_view name, float value) {
      if (cancelled)
        throw std::runtime_error("loading cancelled");
      std::lock_guard lock(mutex);
      phase = name;
      fraction = value;
    });
  });
  try {
    while (pending.wait_for(std::chrono::milliseconds(50)) !=
           std::future_status::ready) {
      std::string name;
      float value;
      {
        std::lock_guard lock(mutex);
        name = phase;
        value = fraction;
      }
      progress(name, value);
    }
  } catch (...) {
    cancelled = true;
    throw;
  }
  auto result = pending.get();
  progress("Starting journey", .98f);
  return result;
}

struct Ride {
  PreparedRide prepared;
  Journey &journey;
  Session &sim;
  Presentation &scene;
  Interface ui;
  Input input;
  std::unique_ptr<Multiplayer> multiplayer;
  std::unique_ptr<audio::Player> sound;
  SceneryAudio scenery;
  int last_profile_scan = -1;
  std::vector<audio::Mobile> nearby;
  std::vector<audio::Walker> walkers;
  std::vector<Mat4> extra_sections;
  std::unique_ptr<Setup> chooser;
  std::optional<Options> request;
  SDL_Window *window;
  std::optional<assets::Season> loaded_season;
  std::optional<render::Frame> frozen_frame;
#ifdef OPENBUS_IMGUI
  std::unique_ptr<DebugView> debug;
#endif
  std::string sweep_phase, sweep_metrics_text;

  double simulation_rate() const {
    return ui.camera_mode ? scene.photo.speed : ui.frozen() ? 0. : 1.;
  }
  bool static_menu() const {
    if (ui.camera_mode)
      return false;
    if (ui.paused && !chooser && length(input.flight_direction()) > 0)
      return false;
    return ui.frozen() && !ui.configuring && !ui.inspector.open() &&
           (!ui.timings.visible || chooser || ui.menu);
  }

  Ride(const Options &options, const Progress &loading, SDL_Window *w,
       bool validate = false)
      : prepared(prepare_ride(options, loading, validate)),
        journey(*prepared.journey), sim(journey.sim), scene(*prepared.scene),
        ui(sim), input(sim, scene, ui, w), window(w) {
    ui.autodrive = journey.automatic;
    if (ui.autodrive)
      ui.driver_status = journey.driver.status();
    if (ui.setup)
      open_setup();
  }
  ~Ride() { sim.audio = {}; }
  void audio_start() {
    if (!sim.options.audio)
      return;
    try {
      sound = std::make_unique<audio::Player>(sim.content,
                                              sim.selection.vehicle.bus);
      const auto *trailer = sim.bus->trailer();
      try {
        audio::SceneConfig config{
            trailer ? trailer->bus : fs::path{},
            sim.options.buses
                ? sim.content.find("Vehicles/MAN_SD202/MAN_D92.bus")
                : fs::path{},
            sim.options.cars != 0};
        auto sections = sim.bus->trailers();
        for (std::size_t i = 1; i < sections.size(); ++i)
          config.additional_trailers.push_back(sections[i].bus);
        sound->configure(config);
      } catch (const std::exception &ex) {
        log::write(log::Level::Warn, "audio",
                   std::string("Nearby audio unavailable: ") + ex.what());
      }
      if (!sim.selection.vehicle.tickets.empty()) {
        audio::SpeechConfig actor{
            sim.selection.map, sim.selection.vehicle.tickets, sim.options.seed};
        if (sim.cabin) {
          const auto &l = sim.cabin->layout();
          if (!l.drivers.empty())
            actor.driver = l.drivers.front().position + Point3{0, .73f, 0};
          if (l.ticket_sale)
            actor.counter = l.ticket_sale->position + Point3{0, .45f, 0};
          auto anchor = [&](const auto &doors, Point3 fallback) {
            for (const auto &door : doors)
              if (door.point < l.points.size() && !l.in_trailer(door.point))
                return l.points[door.point] + Point3{0, 1.55f, 0};
            return fallback;
          };
          actor.entrance = anchor(l.entries, actor.entrance);
          actor.exit = anchor(l.exits, actor.exit);
        }
        try {
          sound->speech(actor);
        } catch (const std::exception &ex) {
          log::write(log::Level::Warn, "audio",
                     std::string("Speech unavailable: ") + ex.what());
        }
      }
      sim.audio = [this](auto kind, auto name) { sound->event(kind, name); };
    } catch (const std::exception &ex) {
      log::write(log::Level::Warn, "audio",
                 std::string("Audio unavailable: ") + ex.what());
    }
  }
  void open_setup() {
    ui.help = ui.menu = ui.paused = false;
    ui.sheet.close();
    ui.atmosphere.close();
    ui.maintenance.close();
    ui.settings.close();
    ui.saves.close();
    ui.drivers.close();
    ui.duties.close();
    ui.inspector.close();
    ui.close_panels();
    ui.setup = true;
    auto options = sim.options;
    options.start_screen = ui.new_game;
    if (!options.start_screen && !sim.options.menu)
      options.setup_page = SetupPage::Service;
    ui.new_game = false;
    ui.settings.apply_next(options);
    ui.drivers.apply_next(options);
    options.coupling = 0;
    options.time = sim.state().time;
    options.date = sim.state().date;
    if (options.selection.service_date)
      options.selection.service_date = options.date;
    options.spawn = sim.landscape.start;
    options.view = scene.cameras.view;
    options.autodrive = ui.autodrive;
    try {
      chooser = std::make_unique<Setup>(sim.content, options);
      chooser->scheduled_buses(sim);
    } catch (const std::exception &ex) {
      ui.setup = false;
      sim.message(ex.what());
    }
  }
  void event(const SDL_Event &e) {
    set_interface_scale(sim.options.ui_scale);
    if (!chooser && !ui.camera_mode && !ui.configuring && !ui.commands.open() &&
        !ui.settings.open() && !ui.saves.open() && !ui.drivers.open() &&
        !ui.duties.open() && !ui.inspector.open() &&
        e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat &&
        !(e.key.mod & SDL_KMOD_SHIFT) &&
        (e.key.scancode == SDL_SCANCODE_F7 ||
         e.key.scancode == SDL_SCANCODE_F12)) {
      const bool save = e.key.scancode == SDL_SCANCODE_F7;
      try {
        auto path = sim.options.save;
        if (path.empty() && !save)
          path = sim.options.resume;
        if (path.empty())
          path = quick_file(sim.content, save);
        if (save) {
          journey.save(path);
          sim.message("Saved journey");
        } else
          request = resume_from(sim.options, path, scene.cameras.view);
      } catch (const std::exception &ex) {
        sim.message(ex.what());
      }
      return;
    }
    if (!chooser) {
      if (!ui.frozen() && e.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
          e.button.button == SDL_BUTTON_LEFT && !ui.minimap.hits.empty()) {
        const float density = SDL_GetWindowPixelDensity(window);
        const auto id =
            ui.minimap.pick(e.button.x * density, e.button.y * density);
        if (const auto peer = std::ranges::find(sim.peers, id, &RemoteBus::id);
            peer != sim.peers.end()) {
          sim.message(peer->details());
          return;
        }
      }
      input.event(e);
      input.settings_controls();
      if (ui.continue_trip) {
        ui.continue_trip = false;
        try {
          sim.continue_trip();
          journey.driver.reset();
          ui.driver_status.clear();
        } catch (const std::exception &e) {
          log::write(log::Level::Info, "timetable", e.what());
          ui.duties.show(sim);
          ui.duties.action(sim, DutyPanel::Key::NextTrip);
          ui.duties.error(
              "No following trip available. Choose another duty or press Esc.");
        }
      }
      if (ui.saves.pending())
        request = ui.saves.apply(journey, scene.cameras.view);
      if (ui.duties.pending()) {
        request = ui.duties.apply(sim, scene);
        if (request) {
          ui.settings.apply_next(*request);
          ui.drivers.apply_next(*request);
        }
      }
      if (ui.setup)
        open_setup();
      return;
    }
    if (ui.drivers.open() || ui.settings.open()) {
      input.event(e);
      input.settings_controls();
      if (!ui.drivers.open() && !ui.settings.open()) {
        auto next = sim.options;
        ui.drivers.apply_next(next);
        ui.settings.apply_next(next);
        chooser->driver(next);
        chooser->preferences(next);
      }
      return;
    }
    try {
      if (setup_event(*chooser, e, window, request, ui.quit)) {
        chooser.reset();
        ui.setup = false;
      }
    } catch (const std::exception &ex) {
      chooser->error(ex.what());
    }
    if (e.type == SDL_EVENT_GAMEPAD_ADDED ||
        e.type == SDL_EVENT_GAMEPAD_REMOVED ||
        e.type == SDL_EVENT_JOYSTICK_ADDED ||
        e.type == SDL_EVENT_JOYSTICK_REMOVED)
      input.event(e);
    if (!chooser)
      return;
    using A = StartScreen::Action;
    const auto command = chooser->requested();
    if (command == A::Quit)
      ui.quit = true;
    else if (command == A::Settings)
      ui.settings.show(sim);
    else if (command == A::Drivers || command == A::NewDriver) {
      ui.drivers.show(sim);
      if (command == A::NewDriver)
        ui.drivers.action(sim, DriverPanel::Key::New);
      if (ui.drivers.typing())
        SDL_StartTextInput(window);
    }
    if (request) {
      ui.drivers.apply_next(*request);
      ui.settings.apply_next(*request);
    }
  }
  void step(bool interactive) {
    if (simulation_rate() == 0)
      return;
    auto controls = interactive && !ui.camera_mode ? input.controls(tick)
                                                   : vehicle::Controls{};
    journey.step(ui.autodrive, controls);
    if (interactive && sim.options.share_drive() && !sim.scripted_drive()) {
      if (!multiplayer)
        multiplayer = std::make_unique<Multiplayer>(sim);
      multiplayer->update(sim);
    }
    ui.driver_status = ui.autodrive ? journey.driver.status() : "";
  }
  void save_photo(render::Device &device, float fraction) {
    auto &photo = scene.photo;
    photo.capture = false;
    try {
      const auto folder = photo_folder(sim.content);
      const auto stamp =
          std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::system_clock::now().time_since_epoch())
              .count();
      const auto file = folder / ("OpenBus-" + std::to_string(stamp) + ".png");
      FolderLock lock(file);
      verify_output(sim.content, file);
      if (fs::exists(file) || fs::is_symlink(file))
        throw std::runtime_error("Photo name in use. Try again.");
      render::write_png(file, scene.capture_photo(device, fraction));
      photo.status = "Saved " + platform::utf8(file.filename());
      log::write(log::Level::Info, "camera", platform::utf8(file));
    } catch (const std::exception &ex) {
      photo.hidden = false;
      photo.status = ex.what();
      log::write(log::Level::Warn, "camera", ex.what());
    }
  }
  void render_frame(render::Device &device, bool final,
                    Benchmark *bench = nullptr, float fraction = 1,
                    [[maybe_unused]] std::uint64_t start_ns = 0) {
    set_interface_scale(sim.options.ui_scale);
    device.set_vsync(sim.options.vsync && !sim.options.frames &&
                     !sim.options.benchmark.samples &&
                     !sim.options.benchmark.sweep_seconds);
    int w = 0, h = 0;
    if (!SDL_GetWindowSizeInPixels(window, &w, &h) || w < 1 || h < 1)
      throw std::runtime_error("drawable size unavailable");
    if (multiplayer)
      multiplayer->present(sim);
    ui.timings.observe(SDL_GetTicksNS());
    if (loaded_season != sim.season) {
      if (loaded_season) {
        device.reset_cache();
        frozen_frame.reset();
      }
      // The next ride can replace this one before background reads finish.
      device.set_image_residency(sim.landscape.image_residency(sim.season));
      device.set_image_read_ahead([library = sim.library, season = sim.season](
                                      const auto &file) mutable {
        return library.image(file, season);
      });
      loaded_season = sim.season;
    }
    if (ui.camera_mode && scene.photo.capture && scene.photo.output_height()) {
      // Leave the last preview on screen until the next normal frame.
      save_photo(device, fraction);
      return;
    }
    const bool cache = static_menu() && !final && !bench && !sim.options.frames;
    const bool reuse =
        cache && frozen_frame && frozen_frame->width == w &&
        frozen_frame->height == h &&
        frozen_frame->effects.panini == sim.options.panini &&
        frozen_frame->effects.panini_squeeze == sim.options.panini_squeeze;
    render::Frame fresh;
    auto *active = &fresh;
    if (!reuse) {
      frozen_frame.reset();
      if (chooser && chooser->home() && !final && !bench &&
          !sim.options.frames) {
        fresh.width = w;
        fresh.height = h;
        fresh.environment.shadows = fresh.environment.sky_enabled = false;
        fresh.mipmaps = sim.options.mipmaps;
        fresh.anisotropy = sim.options.anisotropy;
        fresh.render_scale = sim.options.render_scale;
        fresh.supersampling = sim.options.supersampling;
        fresh.edge_aa = sim.options.edge_aa;
        fresh.effects = sim.options.graphics_effects();
        fresh.fsr1 = sim.options.fsr1;
        fresh.motion_vectors = sim.options.motion_vectors;
        fresh.temporal_upscaler = sim.options.temporal_upscaler;
        fresh.frame_generation = sim.options.frame_generation;
      } else if (cache)
        fresh = scene.build(w, h, fraction);
      else
        active = &scene.build_reused(w, h, fraction);
      if (cache)
        frozen_frame.emplace(std::move(fresh));
    }
    auto &frame = cache ? *frozen_frame : *active;
    frame.mipmaps = sim.options.mipmaps;
    frame.anisotropy = sim.options.anisotropy;
    frame.render_scale = sim.options.render_scale;
    frame.supersampling = sim.options.supersampling;
    frame.edge_aa = sim.options.edge_aa;
    if (!ui.camera_mode)
      frame.effects = sim.options.graphics_effects();
    frame.fsr1 = sim.options.fsr1;
    frame.motion_vectors = sim.options.motion_vectors;
    frame.temporal_upscaler = sim.options.temporal_upscaler;
    frame.frame_generation = sim.options.frame_generation;
    if (ui.camera_mode) {
      frame.motion_vectors = false;
      frame.temporal_upscaler = frame.frame_generation = 0;
    }
    frame.ui.mesh.reset();
    if (reuse)
      frame.ui.items.clear();
    const auto preparation = device.prepare_world(
        frame, !cache && !final && !chooser && !ui.frozen() &&
                   (sound || (sim.options.ui && ui.aids) || ui.stats ||
                    ui.timings.visible));
    if (bench)
      bench->built();
    if (sound && ui.frozen()) {
      sound->update(sim.bus->machine(), {}, false, sim.options.volume, true);
    } else if (sound) {
      const auto head = sim.state().transform();
      const auto *trailer = sim.bus->trailer();
      const auto pos = local_listener(head, frame.camera.position);
      const auto listener = head.point(pos);
      const bool scan = last_profile_scan < 0 ||
                        sim.frame < last_profile_scan ||
                        sim.frame - last_profile_scan >= 8;
      if (scan)
        last_profile_scan = sim.frame;
      nearby.clear();
      walkers.clear();
      if (sim.cabin)
        for (const auto &rider : sim.cabin->outside())
          if (rider.walking)
            walkers.push_back({(std::uint64_t{1} << 63) | rider.id,
                               rider.position, rider.cycle});
      // Hint at approaching sources a few times a second. Never assign an
      // actor, profile ID or voice before the original audible boundary.
      const auto policy = sim.options.strict_scripts ? ScriptPolicy::Strict
                                                     : ScriptPolicy::Installed;
      const auto profile = [&](const Mat4 &pose,
                               auto source) -> std::optional<std::uint16_t> {
        const auto delta = pose.point({}) - listener;
        const auto squared = dot(delta, delta);
        constexpr auto audible = audio::mobile_audible_distance;
        if (squared < audible * audible)
          return sound->profile(source(), policy);
        if (scan && squared < 150.f * 150.f)
          sound->prefetch_profile(source(), policy);
        return {};
      };
      for (const auto &a : sim.landscape.traffic.agents()) {
        if (a.kind == 0 && sim.options.traffic_audio) {
          if (const auto id = profile(
                  a.transform, [&] { return scene.road_source(a.id, false); }))
            nearby.push_back({a.id, false, a.transform, a.speed, 0, a.stopped,
                              *id, false, false, a.horn_distance,
                              a.priority_warning, a.blinker});
        } else if (a.kind == 1)
          walkers.push_back({a.id, a.transform.point({})});
      }
      if (sim.options.traffic_audio)
        for (const auto &bus : sim.scheduled.buses())
          if (const auto id = profile(bus.transform, [&] {
                return scene.road_source(bus.id, true);
              }))
            nearby.push_back({bus.id, true, bus.transform, bus.speed, bus.doors,
                              bus.braking, *id});
      // RailTimetable reserves 128 consecutive identifiers per consist.
      if (sim.options.traffic_audio)
        for (const auto &train : sim.scheduled.trains()) {
          auto id = train.id;
          for (const auto &car : train.cars) {
            if (const auto sound_id =
                    profile(car.transform,
                            [&]() -> const auto & { return car.vehicle; }))
              nearby.push_back({id, false, car.transform, train.speed,
                                train.doors, train.braking, *sound_id, true,
                                (train.platform < 0) != car.reversed});
            ++id;
          }
        }
      extra_sections.clear();
      auto sections = sim.bus->trailers();
      for (std::size_t i = 1; i < sections.size(); ++i)
        extra_sections.push_back(sections[i].transform());
      audio::Scene audio_scene{
          head,
          trailer ? trailer->transform() : Mat4{},
          normalized(cross(frame.camera.up, frame.camera.forward)),
          nearby,
          extra_sections,
          walkers};
      audio_scene.doppler = sim.options.sound_doppler;
      audio_scene.traffic_scripts = {sim.options.ai_script_interval,
                                     sim.options.ai_script_near};
      audio_scene.scenery_scripts = {sim.options.scenery_script_interval,
                                     sim.options.scenery_script_near};
      scenery.attach(audio_scene, *sound, sim, frame.camera.position,
                     frame.environment);
      sound->update(sim.bus->machine(), pos, scene.cameras.inside(),
                    sim.options.volume, false, audio_scene);
    }
    if (sound && ui.inspector.open())
      ui.inspector.sound(sound->stats());
    if (bench)
      bench->mixed(bool(sound));
    bool captured_world = false;
#ifdef OPENBUS_IMGUI
    bool measure = false;
#endif
    if (ui.configuring)
      input.draw_setup(frame);
    else if (chooser && chooser->home()) {
      chooser->draw(frame);
      if (ui.drivers.open() || ui.settings.open())
        ui.draw(frame, sim, scene);
    } else if (chooser && !ui.drivers.open() && !ui.settings.open())
      chooser->draw(frame);
    else {
      if (final && ui.stats && !ui.last.calls) {
        // A single diagnostic capture needs real view counters. Reuse
        // this world for the overlay so mirror cadence only advances once.
        ui.last = device.render_frozen(frame, false);
        captured_world = true;
      }
      bool external = false;
#ifdef OPENBUS_IMGUI
      external = !ui.camera_mode && (ui.stats || ui.timings.visible) &&
                 !ui.modal() && !ui.live_panel() && !ui.coupling &&
                 !ui.manual_sale(sim);
#endif
      ui.draw(frame, sim, scene, external);
#ifdef OPENBUS_IMGUI
      if (external) {
        if (!debug)
          debug = std::make_unique<DebugView>();
        debug->draw(frame,
                    {ui.timings, ui.last, ui.stats, ui.fps, sim.frame,
                     sim.landscape.traffic.agents().size(),
                     EngineReadings::from(sim), !sim.route.services.empty()});
        measure = start_ns && !bench && !captured_world && ui.timings.visible;
      }
#endif
    }
    if (!sweep_phase.empty()) {
      Canvas c(frame);
      // Leave the speed, minimap, route status and bottom-centre hints visible.
      const float x = c.w / 2 - 210, y = c.h - 120;
      c.box(x, y, 420, 48, theme::hud);
      c.text(x + 12, y + 4, 15, sweep_phase, theme::text, 396);
      c.text(x + 12, y + 25, 13, sweep_metrics_text, theme::text, 396);
    }
    if (final)
      write_scene_report(sim, scene, frame, sound ? &sound->stats() : nullptr);
    if (bench)
      bench->prepared(frame);
#ifdef OPENBUS_IMGUI
    if (measure)
      debug->begin(device, start_ns);
#endif
    ui.last = cache || captured_world
                  ? device.render_frozen(frame, reuse || captured_world)
                  : device.render(frame);
#ifdef OPENBUS_IMGUI
    if (measure)
      debug->submitted();
#endif
    if (bench)
      bench->rendered(ui.last);
    if (ui.camera_mode && scene.photo.capture)
      save_photo(device, fraction);
    if (final && !sim.options.capture.empty()) {
      verify_output(sim.content, sim.options.capture);
      render::write_png(sim.options.capture, device.capture());
      std::cout << "Captured " << platform::utf8(sim.options.capture) << " ("
                << w << " x " << h << ")\n";
    }
    device.present();
#ifdef OPENBUS_IMGUI
    if (measure)
      debug->presented(SDL_GetTicksNS());
#endif
  }
  void report(const render::Device &device) const {
    const auto &r = ui.last;
    scene.report_actors(std::cout);
    std::cout << "visible=" << r.visible << " culled=" << r.culled
              << " draw_calls=" << r.calls << " triangles=" << r.triangles
              << " meshes=" << r.resident_meshes << " textures=" << r.textures
              << " missing_textures=" << r.missing_textures
              << " service_models=" << scene.service_count()
              << " service_substitutes=" << scene.service_substitutes()
              << " rail_models=" << scene.rail_models()
              << " rail_substitutes=" << scene.rail_substitutes()
              << " vehicle_substitute=" << scene.substitute()
              << " vehicle_body=" << scene.body_source()
              << " interactions=" << scene.interaction_count()
              << " mirrors=" << r.mirrors
              << " mirror_triangles=" << r.mirror_triangles
              << " geometry_buffer_bytes=" << device.geometry_storage_bytes()
              << '\n';
    if (sound) {
      const auto &a = sound->stats();
      std::cout << "sound_nodes=" << a.nodes << " clips=" << a.loaded
                << " active=" << a.active << " events=" << a.events
                << " spoken=" << a.spoken
                << " speech_missing=" << a.speech_missing
                << " announcements=" << a.announcements
                << " announcement_fallbacks=" << a.announcement_fallbacks
                << " footsteps=" << a.footsteps
                << " steps_dropped=" << a.steps_dropped
                << " trailer_nodes=" << a.trailer_nodes
                << " traffic_nodes=" << a.traffic_nodes
                << " nearby=" << a.nearby << " audio_profiles=" << a.profiles
                << " audio_prefetched=" << a.profiles_prefetched
                << " profile_errors=" << a.profile_errors
                << " rail_nearby=" << a.rail_nearby
                << " scripted_nearby=" << a.scripted_nearby
                << " traffic_script_calls=" << a.traffic_script_calls
                << " traffic_active=" << a.traffic_active
                << " traffic_script_errors=" << a.traffic_script_errors
                << " walkers_nearby=" << a.walkers_nearby
                << " outdoor_steps=" << a.outdoor_steps
                << " traffic_horns=" << a.traffic_horns
                << " ambient_profiles=" << a.ambient_profiles
                << " ambient_errors=" << a.ambient_errors
                << " ambient_replacements=" << a.ambient_replacements
                << " ambient_skipped=" << a.ambient_skipped
                << " ambient_nearby=" << a.ambient_nearby
                << " ambient_scripted=" << a.ambient_scripted
                << " ambient_script_calls=" << a.ambient_script_calls
                << " ambient_script_errors=" << a.ambient_script_errors
                << " ambient_events=" << a.ambient_events
                << " ambient_active=" << a.ambient_active
                << " speech_dropped=" << a.speech_dropped
                << " audio_frames=" << a.frames
                << " unavailable_clips=" << a.missing << '\n';
    }
    journey.finish();
  }
};
void launch_map_editor(const Content &content, Setup &chooser) {
  const auto *base = SDL_GetBasePath();
  if (!base) {
    chooser.error(std::string("Cannot locate map editor: ") + SDL_GetError());
    return;
  }
  const auto executable = std::string(base) + OPENBUS_EDITOR_NAME;
  const auto root = platform::utf8(content.root());
  const char *args[]{executable.c_str(),
                     "--game-dir",
                     root.c_str(),
                     "--map",
                     chooser.selected_map().c_str(),
                     nullptr};
  const auto properties = SDL_CreateProperties();
  SDL_Process *process = nullptr;
  if (properties &&
      SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER,
                             args) &&
      SDL_SetBooleanProperty(properties,
                             SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true))
    process = SDL_CreateProcessWithProperties(properties);
  if (process)
    SDL_DestroyProcess(process);
  else
    chooser.error(std::string("Cannot launch map editor: ") + SDL_GetError());
  if (properties)
    SDL_DestroyProperties(properties);
}

std::unique_ptr<Ride> startup_menu(Options &options, const Content &content,
                                   SDL_Window *window, render::Device &device,
                                   const Progress &progress) {
  Setup chooser(content, options, false);
  DrivingReport report;
  report.preview(content, options);
  DriverPanel drivers;
  SettingsPanel settings;
  std::unique_ptr<input::Devices> controls_devices;
  std::unique_ptr<DeviceSetup> controls_editor;
  std::optional<Options> request;
  bool quit = false, dirty = true;
  // Open controllers so SDL delivers button events before Input exists.
  std::map<SDL_JoystickID,
           std::unique_ptr<SDL_Gamepad, decltype(&SDL_CloseGamepad)>>
      pads;
  auto event = [&](const SDL_Event &e) {
    set_interface_scale(options.ui_scale);
    if (e.type == SDL_EVENT_QUIT ||
        e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
      quit = true;
      return;
    }
    if (e.type == SDL_EVENT_GAMEPAD_ADDED) {
      if (!pads.contains(e.gdevice.which))
        if (auto *pad = SDL_OpenGamepad(e.gdevice.which))
          pads.try_emplace(e.gdevice.which, pad, SDL_CloseGamepad);
    } else if (e.type == SDL_EVENT_GAMEPAD_REMOVED)
      pads.erase(e.gdevice.which);
    dirty = dirty || menu_redraw(e);
    MenuContext context(content, options, report);
    if (controls_editor) {
      if (e.type == SDL_EVENT_JOYSTICK_ADDED ||
          e.type == SDL_EVENT_JOYSTICK_REMOVED) {
        controls_devices->scan();
        controls_editor->disconnected();
      } else if (controls_editor->event(e, window)) {
        controls_editor.reset();
        controls_devices.reset();
        chooser.preferences(options);
      }
    } else if (drivers.open()) {
      driver_panel_event(drivers, context, window, e);
      if (!drivers.open())
        chooser.driver(options);
    } else if (settings.open()) {
      const bool editing_name = settings.editing_name();
      settings_event(settings, context, window, e);
      sync_name_input(window, editing_name, settings);
      if (settings.take_controls_request()) {
        try {
          controls_devices =
              std::make_unique<input::Devices>(load_profile(content, options));
          controls_editor =
              std::make_unique<DeviceSetup>(context, *controls_devices, true);
        } catch (const std::exception &ex) {
          settings.close();
          chooser.error(ex.what());
        }
      }
      if (!settings.open())
        chooser.preferences(options);
    } else {
      try {
        if (setup_event(chooser, e, window, request, quit))
          quit = true;
      } catch (const std::exception &ex) {
        chooser.error(ex.what());
        return;
      }
      using A = StartScreen::Action;
      const auto action = chooser.requested();
      if (action == A::Quit)
        quit = true;
      else if (action == A::Settings)
        settings.show(context);
      else if (action == A::MapEditor)
        launch_map_editor(content, chooser);
      else if (action == A::Drivers || action == A::NewDriver) {
        drivers.show(context);
        if (action == A::NewDriver)
          drivers.action(context, DriverPanel::Key::New);
        if (drivers.typing())
          SDL_StartTextInput(window);
      }
    }
  };
  while (!quit) {
    set_interface_scale(options.ui_scale);
    if (dirty && !(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED)) {
      device.set_vsync(options.vsync);
      [[maybe_unused]] trace::FrameScope trace_frame;
      render::Frame frame;
      if (SDL_GetWindowSizeInPixels(window, &frame.width, &frame.height) &&
          frame.width > 0 && frame.height > 0) {
        frame.environment.shadows = frame.environment.sky_enabled = false;
        frame.mipmaps = options.mipmaps;
        frame.anisotropy = options.anisotropy;
        frame.render_scale = options.render_scale;
        frame.supersampling = options.supersampling;
        frame.edge_aa = options.edge_aa;
        frame.effects = options.graphics_effects();
        frame.fsr1 = options.fsr1;
        frame.motion_vectors = options.motion_vectors;
        frame.temporal_upscaler = options.temporal_upscaler;
        frame.frame_generation = options.frame_generation;
        chooser.draw(frame);
        MenuContext context(content, options, report);
        if (drivers.open())
          drivers.draw(frame, context);
        if (settings.open())
          settings.draw(frame, context);
        if (controls_editor)
          controls_editor->draw(frame);
        device.render(frame);
        device.present();
      }
      dirty = false;
    }
    SDL_Event e;
    if (chooser.audit_pending() || chooser.preview_pending()) {
      if (!SDL_WaitEventTimeout(&e, chooser.preview_animating() ? 12 : 100)) {
        dirty = true;
        continue;
      }
      dirty = true;
    } else if (!SDL_WaitEvent(&e))
      throw std::runtime_error(SDL_GetError());
    event(e);
    while (!quit && !request && SDL_PollEvent(&e))
      event(e);
    if (quit)
      break;
    if (request) {
      auto next = std::exchange(request, std::nullopt);
      try {
        progress("Opening map", 0);
        auto ride = std::make_unique<Ride>(*next, progress, window, true);
        options = ride->sim.options;
        device.reset_cache();
        return ride;
      } catch (const std::exception &ex) {
        log::write(log::Level::Error, "journey", ex.what());
        chooser.error(ex.what());
        dirty = true;
      }
    }
  }
  return {};
}

// Measure complete presented-frame intervals, including input and presentation.
using SweepSample = std::array<double, 4>;
using SweepRows = std::vector<SweepSample>;
constexpr std::array<std::string_view, 4> sweep_metrics{
    "FPS", "Draw calls", "Triangles", "Textures"};

std::string sweep_number(double value, int precision = 1) {
  std::ostringstream out;
  out << std::fixed << std::setprecision(precision) << value;
  return out.str();
}

std::string sweep_stats(const SweepRows &rows, std::size_t metric) {
  if (rows.empty())
    return "No samples";
  std::vector<double> values;
  values.reserve(rows.size());
  for (const auto &row : rows)
    values.push_back(row[metric]);
  std::sort(values.begin(), values.end());
  const auto rank = [&](std::size_t percent) {
    return values[(percent * values.size() - 1) / 100];
  };
  const double mean = std::accumulate(values.begin(), values.end(), 0.) /
                      static_cast<double>(values.size());
  // FPS average is throughput (frames divided by total frame duration).
  const double average =
      metric == 0 ? static_cast<double>(values.size()) /
                        std::accumulate(values.begin(), values.end(), 0.,
                                        [](double sum, double fps) {
                                          return sum + 1 / fps;
                                        })
                  : mean;
  const int precision = metric == 0 ? 1 : 0;
  return sweep_number(average, precision) + " / " +
         sweep_number(rank(90), precision) + " / " +
         sweep_number(rank(99), precision);
}

void settings_sweep(Ride &ride, render::Device &device, SDL_Window *window) {
  using Clock = std::chrono::steady_clock;
  auto &options = ride.sim.options;
  SweepRows rows;
  const double duration = options.benchmark.sweep_seconds;
  double accumulator = 0;
  // Finish an initial draw before starting the wall-clock measurement.
  ride.render_frame(device, false);
  const auto start = Clock::now();
  auto last = start;
  SweepSample latest{};
  double next_overlay = 0;
  while (true) {
    [[maybe_unused]] trace::FrameScope trace_frame;
    const auto now = Clock::now();
    SDL_Event event;
    while (SDL_PollEvent(&event))
      if (event.type == SDL_EVENT_QUIT ||
          event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
        throw std::runtime_error("driving benchmark cancelled");
    const double elapsed = std::chrono::duration<double>(now - start).count();
    if (elapsed >= duration)
      break;
    accumulator += std::chrono::duration<double>(now - last).count();
    last = now;
    // Match interactive fixed-tick timing, including its catch-up bound.
    accumulator = std::min(accumulator, .2);
    while (accumulator >= .02) {
      ride.step(false);
      accumulator -= .02;
    }
    if (elapsed >= next_overlay) {
      next_overlay = elapsed + .5;
      ride.sweep_phase = "Baseline | " +
                         std::to_string(static_cast<int>(elapsed)) + "/" +
                         std::to_string(static_cast<int>(duration)) + "s";
      ride.sweep_metrics_text = "FPS " + sweep_number(latest[0]) + " | Draws " +
                                sweep_number(latest[1], 0) + " | Triangles " +
                                sweep_number(latest[2], 0) + " | Textures " +
                                sweep_number(latest[3], 0);
    }
    ride.render_frame(
        device, false, nullptr,
        std::clamp(static_cast<float>(accumulator / .02), 0.f, .999999f));
    const double seconds =
        std::chrono::duration<double>(Clock::now() - now).count();
    const auto &stats = ride.ui.last;
    latest = {1 / std::max(seconds, 1e-9), static_cast<double>(stats.calls),
              static_cast<double>(stats.triangles),
              static_cast<double>(stats.textures)};
    rows.push_back(latest);
  }
  ride.sim.audio = {};
  ride.sound.reset();
  std::array<std::string, 4> results;
  std::cout << "Baseline (" << rows.size() << " frames), Avg / P90 / P99\n";
  for (std::size_t metric = 0; metric < sweep_metrics.size(); ++metric) {
    results[metric] = sweep_stats(rows, metric);
    std::cout << "  " << sweep_metrics[metric] << " " << results[metric]
              << '\n';
  }
  std::cout << std::flush;
  // Present an immutable report until the operator closes the window.
  bool quit = false;
  do {
    [[maybe_unused]] trace::FrameScope trace_frame;
    render::Frame frame;
    SDL_GetWindowSizeInPixels(window, &frame.width, &frame.height);
    frame.environment.shadows = frame.environment.sky_enabled = false;
    const float scale = std::min(static_cast<float>(frame.width) / 1366.f,
                                 static_cast<float>(frame.height) / 768.f);
    const auto text = [&](float x, float y, float size, std::string value) {
      frame.ui.text(x * scale, y * scale, size * scale, std::move(value));
    };
    frame.ui.box(0, 0, static_cast<float>(frame.width),
                 static_cast<float>(frame.height), theme::canvas);
    text(32, 40, 30, "Benchmark complete");
    text(32, 90, 18, "Per-frame metrics  |  Avg / P90 / P99 (nearest rank)");
    for (std::size_t metric = 0; metric < sweep_metrics.size(); ++metric)
      text(330.f + 255.f * static_cast<float>(metric), 150, 18,
           std::string(sweep_metrics[metric]));
    text(32, 210, 17, "Baseline");
    text(32, 234, 14, std::to_string(rows.size()) + " frames");
    for (std::size_t metric = 0; metric < sweep_metrics.size(); ++metric)
      text(330.f + 255.f * static_cast<float>(metric), 210, 16,
           results[metric]);
    text(32, 708, 16, "Close the window to exit.");
    device.render(frame);
    device.present();
    SDL_Event event;
    if (!SDL_WaitEvent(&event))
      throw std::runtime_error(SDL_GetError());
    while (event.type != SDL_EVENT_QUIT &&
           event.type != SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
           event.type != SDL_EVENT_WINDOW_EXPOSED) {
      if (!SDL_WaitEvent(&event))
        throw std::runtime_error(SDL_GetError());
    }
    quit = event.type == SDL_EVENT_QUIT ||
           event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED;
  } while (!quit);
}

} // namespace

int desktop(Options options) {
  SDL sdl;
  const auto backend = render::desktop_backend();
  auto flags = backend.window_flags | SDL_WINDOW_RESIZABLE |
               SDL_WINDOW_HIGH_PIXEL_DENSITY;
  if (options.benchmark.sweep_seconds)
    flags &= ~SDL_WINDOW_RESIZABLE;
  if (options.hidden)
    flags |= SDL_WINDOW_HIDDEN;
  if (options.fullscreen && !options.hidden)
    flags |= SDL_WINDOW_FULLSCREEN;
  Window window(
      SDL_CreateWindow("OpenBus", options.width, options.height, flags),
      SDL_DestroyWindow);
  if (!window)
    throw std::runtime_error(SDL_GetError());
  SDL_SetWindowMinimumSize(window.get(), 480, 270);
  // A ride may own pending graphics timers. Release them before the device.
  std::unique_ptr<render::Device> device;
  std::unique_ptr<Ride> ride;
  if (!options.menu && !options.frames && !options.benchmark.samples &&
      !options.benchmark.sweep_seconds && options.resume.empty() &&
      !options.checkpoint && options.situation.empty() && !options.duty &&
      !options.demo && !options.autodrive && options.drive.empty())
    options.cold = options.cold || !options.auto_start_bus;
  const bool start_menu = options.menu && !options.frames &&
                          !options.benchmark.samples &&
                          options.resume.empty() && !options.checkpoint;
  std::optional<Content> menu_content;
  std::unique_ptr<assets::Library> menu_assets;
  if (start_menu) {
    menu_content.emplace(options.root.empty() ? discover_game() : options.root);
    menu_assets = std::make_unique<assets::Library>(*menu_content);
  }
  device = backend.open(
      window.get(),
      [&](const auto &file) {
        if (!ride && menu_assets)
          return menu_assets->image(file);
        if (!ride)
          throw std::logic_error(
              "image requested before content initialization");
        return ride->sim.landscape.image(file, ride->sim.season);
      },
      options.vsync && options.frames == 0);
  device->enable_parallel_image_loading();
  std::cout << backend.name << " " << device->adapter() << std::endl;
  std::uint64_t last_load = 0;
  std::string last_load_phase;
  const auto progress = [&](std::string_view name, float fraction) {
    if (options.hidden)
      return;
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
      if (event.type == SDL_EVENT_QUIT ||
          event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ||
          (event.type == SDL_EVENT_KEY_DOWN &&
           event.key.scancode == SDL_SCANCODE_ESCAPE))
        throw std::runtime_error("loading cancelled");
    }
    if (SDL_GetWindowFlags(window.get()) &
        (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN))
      return;
    auto now = SDL_GetTicks();
    if (last_load && now - last_load < 50 && name == last_load_phase &&
        fraction < 1)
      return;
    last_load = now;
    last_load_phase = name;
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window.get(), &w, &h);
    if (w > 0 && h > 0) {
      device->render(loading_screen(w, h, name, fraction));
      device->present();
    }
  };
  if (start_menu) {
    ride =
        startup_menu(options, *menu_content, window.get(), *device, progress);
    if (!ride)
      return 0;
    menu_assets.reset();
    menu_content.reset();
  } else {
    progress("Opening map", 0);
    ride = std::make_unique<Ride>(options, progress, window.get());
  }
  ride->audio_start();
  platform::FrameThread placement(platform::FrameThread::Role::Host);
  if (options.verbose && placement.active())
    std::cout << "OpenBus frame workers prefer the shared L3 cache\n";
  if (options.benchmark.sweep_seconds) {
    settings_sweep(*ride, *device, window.get());
  } else if (options.benchmark.samples) {
    Benchmark run(options.benchmark, backend.name, device.get());
    run.run([&](Benchmark *bench) {
      [[maybe_unused]] trace::FrameScope trace_frame;
      SDL_Event e;
      while (SDL_PollEvent(&e))
        if (e.type == SDL_EVENT_QUIT ||
            e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ||
            (e.type == SDL_EVENT_KEY_DOWN &&
             e.key.scancode == SDL_SCANCODE_ESCAPE))
          throw std::runtime_error("benchmark cancelled");
      const auto [steps, fraction] = run.advance();
      for (int n = 0; n < steps; ++n)
        ride->step(false);
      if (bench)
        bench->simulated(ride->sim.frame);
      ride->render_frame(*device, false, bench,
                         ride->ui.frozen() ? 1.f : fraction);
    });
    run.report(ride->sim.content);
  } else if (options.frames > 0) {
    int rendered = 0;
    for (int i = 0; i < options.frames; ++i) {
      [[maybe_unused]] trace::FrameScope trace_frame;
      const auto start_ns = options.frame_chart ? SDL_GetTicksNS() : 0;
      if (!options.capture_initial &&
          (options.resume.empty() || options.explicit_frames))
        ride->step(false);
      if (i % 20 == 0) {
        SDL_Event e;
        while (SDL_PollEvent(&e))
          if (e.type == SDL_EVENT_QUIT) {
            ride->ui.quit = true;
            break;
          }
        if (ride->ui.quit)
          break;
      }
      const bool final = i == options.frames - 1;
      // Exercise mirror cadence, streaming and temporal history without
      // including a live timing chart in a repeatable capture.
      if (final || !options.hidden || options.frame_chart ||
          options.render_every_frame) {
        ride->render_frame(*device, final, nullptr, 1, start_ns);
        ++rendered;
      }
    }
    if (options.render_every_frame)
      std::cout << "rendered_frames=" << rendered << '\n';
  } else {
    ride->render_frame(*device, false);
    std::unique_ptr<vehicle::wheel::Adapter> wheel;
    if (options.wheel_feedback && !options.hidden)
      wheel = std::make_unique<vehicle::wheel::Adapter>(
          ride->input.controllers(), *options.wheel_feedback);
    std::uint64_t last = SDL_GetTicksNS();
    double accumulator = 0;
    while (!ride->ui.quit) {
      SDL_Event event;
      bool redraw = !ride->static_menu();
      auto dispatch = [&](const SDL_Event &event) {
        if (wheel)
          wheel->event(event);
        const bool was_frozen = ride->ui.frozen();
        const bool chooser_only = ride->chooser && !ride->ui.drivers.open() &&
                                  !ride->ui.settings.open();
        const bool home = chooser_only && ride->chooser->home();
        const bool editing_name = ride->ui.settings.editing_name();
        ride->event(event);
        sync_name_input(window.get(), editing_name, ride->ui.settings);
        if (ride->multiplayer && !ride->sim.options.online) {
          ride->multiplayer.reset();
          ride->sim.peers.clear();
          ride->ui.minimap.hits.clear();
        }
        const bool changed =
            menu_redraw(event) || was_frozen != ride->ui.frozen();
        redraw = redraw || changed;
        // Chooser inputs only change pending options. Hover and expose
        // also leave the world intact. Other events can alter live state.
        const bool chooser_input =
            chooser_only && ride->chooser && home == ride->chooser->home() &&
            (event.type == SDL_EVENT_KEY_DOWN ||
             event.type == SDL_EVENT_KEY_UP ||
             event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
             event.type == SDL_EVENT_MOUSE_BUTTON_UP ||
             event.type == SDL_EVENT_MOUSE_MOTION ||
             event.type == SDL_EVENT_MOUSE_WHEEL ||
             event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
        const bool hover =
            event.type == SDL_EVENT_MOUSE_MOTION && !event.motion.state;
        if (changed && !chooser_input && !hover &&
            event.type != SDL_EVENT_WINDOW_EXPOSED)
          ride->frozen_frame.reset();
      };
      if (ride->static_menu()) {
        if (wheel)
          wheel->release();
        if ((ride->ui.atmosphere.open() && ride->ui.atmosphere.loading()) ||
            (ride->chooser && (ride->chooser->audit_pending() ||
                               ride->chooser->preview_pending()))) {
          if (SDL_WaitEventTimeout(
                  &event, ride->chooser && ride->chooser->preview_animating()
                              ? 12
                              : 100))
            dispatch(event);
          redraw = true;
        } else {
          if (!SDL_WaitEvent(&event))
            throw std::runtime_error(SDL_GetError());
          dispatch(event);
        }
        ride->ui.timings.previous = 0;
        last = SDL_GetTicksNS();
        accumulator = 0;
      }
      while (!ride->ui.quit && !ride->ui.remove_bus && !ride->request &&
             SDL_PollEvent(&event))
        dispatch(event);
      if (ride->ui.quit)
        break;
      if (ride->ui.remove_bus) {
        if (wheel)
          wheel->release();
        options = ride->sim.options;
        ride->ui.settings.apply_next(options);
        ride->ui.drivers.apply_next(options);
        ride->sim.report.commit(ride->sim);
        options.menu = options.start_screen = true;
        // A finished journey's selected clock is not an explicit time for
        // the next service opened from the standalone menu.
        options.explicit_time = false;
        options.resume.clear();
        options.checkpoint.reset();
        menu_content.emplace(ride->sim.content);
        menu_assets = std::make_unique<assets::Library>(*menu_content);
        ride.reset();
        device->reset_cache();
        ride = startup_menu(options, *menu_content, window.get(), *device,
                            progress);
        menu_assets.reset();
        menu_content.reset();
        if (!ride)
          return 0;
        ride->audio_start();
        redraw = true;
        last = SDL_GetTicksNS();
        accumulator = 0;
      }
      if (ride->request) {
        if (wheel)
          wheel->release();
        auto next = *ride->request;
        ride->request.reset();
        try {
          // Force script, model and pose validation before replacing the active
          // session.
          auto pending =
              std::make_unique<Ride>(next, progress, window.get(), true);
          ride->sim.report.commit(ride->sim);
          pending->sim.report.refresh(pending->sim);
          ride = std::move(pending);
          device->reset_cache();
          ride->audio_start();
          redraw = true;
        } catch (const std::exception &ex) {
          log::write(log::Level::Error, "journey", ex.what());
          redraw = true;
          if (ride->chooser)
            ride->chooser->error(ex.what());
          else if (ride->ui.duties.open())
            ride->ui.duties.error(ex.what());
          else if (ride->ui.saves.open())
            ride->ui.saves.error(ex.what());
          else
            ride->sim.message(ex.what());
        }
        last = SDL_GetTicksNS();
        accumulator = 0;
      }
      if (SDL_GetWindowFlags(window.get()) & SDL_WINDOW_MINIMIZED) {
        if (wheel)
          wheel->release();
        ride->ui.timings.previous = 0;
        SDL_Delay(50);
        last = SDL_GetTicksNS();
        continue;
      }
      [[maybe_unused]] trace::FrameScope trace_frame;
      const auto now = SDL_GetTicksNS();
      const double seconds =
          std::min(.2, static_cast<double>(now - last) * 1e-9);
      last = now;
      if (seconds > .001) {
        const auto instant = static_cast<float>(1 / seconds);
        auto &fps = ride->ui.fps;
        fps = fps > 0 ? .92f * fps + .08f * instant : instant;
      }
      if (!ride->chooser)
        ride->input.flight(static_cast<float>(seconds));
      if (const auto rate = ride->simulation_rate(); rate > 0) {
        accumulator += seconds * rate;
        while (accumulator >= .02) {
          ride->step(true);
          accumulator -= .02;
        }
      }
      const auto flags_now = SDL_GetWindowFlags(window.get());
      const bool drawable =
          !(flags_now & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED));
      if (wheel) {
        const auto &current = ride->sim.options;
        const bool active = (flags_now & SDL_WINDOW_INPUT_FOCUS) &&
                            !(flags_now & SDL_WINDOW_HIDDEN) &&
                            !ride->ui.frozen() && !ride->ui.autodrive &&
                            !current.demo && current.drive.empty();
        wheel->update(ride->input.controllers(),
                      ride->sim.bus->feedback(options.wheel_gain,
                                              options.wheel_vibration),
                      active, SDL_GetTicks());
      }
      ride->input.update_cursor();
      // The autonomous simulation keeps ticking even when the drawable is
      // unavailable.
      if (drawable && (redraw || !ride->static_menu()))
        ride->render_frame(
            *device, false, nullptr,
            ride->simulation_rate() == 0
                ? 1.f
                : std::clamp(static_cast<float>(accumulator / .02), 0.f,
                             .999999f),
            now);
      else if (!drawable && ride->sound)
        // Avoid replaying stale spatial audio while no frame is being
        // assembled.
        ride->sound->update(ride->sim.bus->machine(), {}, false,
                            ride->sim.options.volume, true);
      // Bound interactive presentation only. The accumulator measures
      // elapsed time including presentation, vsync and any explicit wait.
      const int limit = ride->sim.options.max_fps;
      const Uint64 minimum =
          limit ? Uint64{1000000000} / static_cast<Uint64>(limit) : 0;
      const auto elapsed = SDL_GetTicksNS() - now;
      const Uint64 period = (ride->ui.frozen() || !drawable)
                                ? std::max(minimum, Uint64{14000000})
                                : minimum;
      if (period > elapsed)
        SDL_DelayNS(period - elapsed);
    }
  }
  ride->report(*device);
  // Publish finite-run diagnostics before destroying the graphics device.
  std::cout << std::flush;
  return 0;
}
} // namespace openbus::app
