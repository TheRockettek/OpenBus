#include "announcement.hpp"
#include "climate.hpp"
#include "dynamics.hpp"
#include "equipment.hpp"
#include "maintenance.hpp"
#include "passengers/passenger.hpp"
#include "script_texture.hpp"
#include "terminal.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace openbus::vehicle {

namespace {
constexpr double tick_seconds = 1.0 / 50.0;
constexpr float dt = static_cast<float>(tick_seconds);

enum class Doors {
  StopBrake,
  Master,
  Single,
  Pair,
  DriverAft,
  ManualAft,
  Selectable,
  Coach,
  Rotary,
  Electric,
  Lever,
  All,
  AllClose,
  FrontOnly,
  Separate,
  EnableAft,
  Remember,
  Vdv
};

float axis(float value, float low = 0) {
  return std::isfinite(value) ? std::clamp(value, low, 1.0f) : 0;
}

double time_of_day(double seconds) {
  if (!std::isfinite(seconds))
    throw std::invalid_argument("time must be finite");
  const auto t = std::fmod(seconds, 86400.0);
  return t >= 0 ? t : std::min(t + 86400, std::nextafter(86400.0, 0.0));
}

int numeric_line(std::string_view text) {
  if (text.empty())
    return -1;
  int result = 0;
  const auto [end, ec] =
      std::from_chars(text.data(), text.data() + text.size(), result);
  return ec == std::errc{} && end == text.data() + text.size() && result <= 9999
             ? result
             : -1;
}
} // namespace

struct Bus::Impl {
  Spec spec;
  Program program;
  Machine vm;
  VehicleHost host;
  State state;
  detail::TerminalController panel{program, vm, host, state};
  detail::EquipmentController equipment;
  detail::ClimateController climate{program, vm, state};
  detail::MaintenanceController workshop;
  detail::Dynamics dynamics;
  detail::ScriptTextures textures;
  std::function<float(std::chrono::year_month_day, float)> sun_altitude;
  double remainder = 0, clock = 0;
  std::uint64_t service_ticks = 0, simulation_ticks = 0, script_ticks = 0,
                service_days = 0;
  unsigned script_hz = 50, pending_script_ticks = 0, script_phase = 0;
  std::optional<std::chrono::sys_days> service_day;
  std::unique_ptr<Config> launch;
  std::size_t service_origin = 0;
  std::vector<std::size_t> boundaries;
  std::size_t leg_index = 0;
  std::string stop_triggers;
  bool efad_printer = false, atron_printer = false;
  bool explicit_ibis_step = false, last_stop_name = false,
       tt_stop_index = false;
  int starter_timer = -1, shutdown_timer = -1, starter_delay = 0;
  std::string_view shutdown_control = "kw_m_engineshutdown";
  bool timed_shutdown = false;
  std::array<std::string, 2> dispatcher_fields;
  std::size_t dispatcher_page = 0, dispatcher_digit = 0;
  int dispatcher_ticks = 0;
  bool pending_front = false, stop_switch = false, rear_hold = false;
  int start_mode = 0, starter_wait = 0;
  bool standby_start = false, aux_start = false, rotary_key = false,
       abs_test = false;
  bool electric_key = false;
  bool timed_key = false, two_press = false, button_front = false;
  bool separate_starter = false, removable_key = false, serial_hybrid = false;
  bool elfa_drive = false, isam_drive = false, delayed_power = false,
       legacy_selector = false;
  bool park_interlock = false, pedal_interlock = false, front_parking = false,
       rear_parking = false;
  bool station_interlock = false, timed_door_buttons = false,
       timed_middle_door = false, direct_front_stop_brake = false;
  bool rear_release_switch = false, auto_rear_release = false;
  int parking_release = 0;
  int front_button = 0, rear_button = 0;
  std::array<float, 5> openings{};
  std::size_t door_count = 1;
  std::array<int, 3> extra_buttons{};
  std::uint16_t passenger_requests = 0;
  int stop_wait = 0;
  int deferred_front = 0;
  std::size_t frame_budget = 1000000;
  Doors layout = Doors::StopBrake;

  explicit Impl(const Config &c)
      : spec(Spec::load(c.bus)),
        program(Program::vehicle(c.bus, c.parent, c.script_policy)),
        equipment(program, vm, state, c.script_policy),
        workshop(program, vm, state, spec, c), dynamics(spec, state, vm, c),
        textures(c), sun_altitude(c.sun_altitude), clock(time_of_day(c.time)) {
    if (c.script_interval < 1 || c.script_interval > 2)
      throw std::invalid_argument("expected player script interval 1 or 2");
    script_hz = c.script_hz ? c.script_hz : 50 / c.script_interval;
    if (script_hz != 25 && script_hz != 50 && script_hz != 60)
      throw std::invalid_argument(
          "expected player script rate 25, 50 or 60 Hz");
    if (!program.blocks.contains("frame"))
      throw std::runtime_error(c.bus.string() + ": no player {frame} script");
    if (c.service_day) {
      if (!c.service_day->ok() || c.service_day->year() < std::chrono::year{1})
        throw std::invalid_argument("expected a valid timetable service date");
      service_day = std::chrono::sys_days{*c.service_day};
    }
    if (equipment.uses_auxiliary())
      program.notes.push_back(
          "Kneeling control connects the unbound VDV button and auxiliary tank "
          "to the two service circuits");
    host.number = from_utf8(c.number);
    if (!c.depot.empty())
      host.depot = Depot::load(c.depot);
    if (c.prepared_schedule)
      host.schedule = *c.prepared_schedule;
    else if (!c.schedule.empty())
      host.schedule = Schedule::load(c.schedule, c.selection);
    boundaries = c.service_boundaries;
    if (!boundaries.empty() &&
        (!host.schedule || host.schedule->stops.empty() ||
         boundaries.back() != host.schedule->stops.size() - 1 ||
         std::adjacent_find(boundaries.begin(), boundaries.end(),
                            std::greater_equal<>()) != boundaries.end()))
      throw std::invalid_argument(
          "expected increasing service boundaries ending at the final stop");
    if (!c.tickets.empty())
      host.tickets = load_tickets(c.tickets);
    if (!c.fonts.empty())
      host.load_fonts(c.fonts);
    textures.bind(host);
    host.height_above_point = [this](float x, float y, float z) {
      return dynamics.clearance({x, y, z});
    };
    vm.seed = c.seed;
    vm.locals.enable_index();
    vm.callback = [this](std::string_view name, Machine &machine) {
      return textures.handle(name, machine) ||
             service_callback(name, machine) || host.handle(name, machine);
    };
    vm.string_vars["number"] = host.number;
    vm.string_vars["ident"] = from_utf8(spec.model);
    if (host.depot)
      vm.string_vars["yard"] = host.depot->name;
    vm.system["timegap"] = dt;
    calendar(c.date);
    climate.weather(c.temperature, 0, 0);
    auto &vars = vm.locals;
    vars["giventicket"] = -1; // no physical or script-produced ticket
    // TForm_main translates the setting into a multiplier before
    // TProgMan publishes it to the newly created player vehicle.
    constexpr std::array<float, 5> wear{1500000.f, .01f, .1f, 1.f, 10.f};
    if (c.wear_lifespan < 0 || c.wear_lifespan >= static_cast<int>(wear.size()))
      throw std::invalid_argument(
          "wear_lifespan index must be between 0 and 4");
    vars["wearlifespan"] = wear[static_cast<std::size_t>(c.wear_lifespan)];
    vars["cabinair_temp"] = 20;
    vars["cabinair_abshum"] = 9;
    climate.after_frame();
    vars["schedule_active"] = host.schedule ? 1 : 0;
    if (host.schedule) {
      state.line = to_utf8(host.schedule->line);
      state.destination = to_utf8(host.schedule->target);
    }
    clocks();
    run("init");
    if (program.blocks.contains("macro:powerblind_frame"))
      vars.try_emplace("powerblind_signcontroller_input", -1.f);
    climate.after_frame();
    controls();
    identify_doors(c.bus);
    const bool manual = uses("trigger:kw_s_1", "antrieb_getr_gang") &&
                        uses("trigger:kw_s_n", "antrieb_getr_gang") &&
                        uses("trigger:kw_s_r", "antrieb_getr_gang");
    const bool automatic =
        legacy_selector || program.blocks.contains("trigger:automatic_d");
    const bool selectable = uses("macro:antrieb_frame", "antrieb_frame_manual");
    if (c.manual_transmission && (!manual || (automatic && !selectable)))
      throw std::runtime_error(c.bus.string() +
                               ": no compatible manual transmission script");
    state.manual = manual && (c.manual_transmission || !automatic);
    if (state.manual && selectable) {
      vars["gearbox_sv_req"] = 1;
      // Some variants share every lever trigger yet the body and
      // dashboard script maps this request to a second automatic.
      // Ask that selector on an isolated VM before accepting manual.
      if (uses("macro:klappern_frame", "gearbox_sv_req") &&
          uses("macro:klappern_frame", "gearbox_sv") &&
          uses("macro:antrieb_frame", "gearbox_sv")) {
        Machine preview = vm;
        preview.callback = {};
        preview.event = {};
        preview.run(program, "macro:klappern_frame");
        if (preview.locals["gearbox_sv"] != 0)
          throw std::runtime_error(
              c.bus.string() +
              ": no compatible manual transmission script"
              " (the installed dashboard selects an automatic gearbox)");
      }
    }
    refresh();
    int initial_code = -1;
    if (host.schedule && host.depot) {
      const auto &terms = host.depot->termini;
      const auto it =
          std::find_if(terms.begin(), terms.end(), [&](const auto &t) {
            return t.name == host.schedule->target;
          });
      if (it != terms.end()) {
        initial_code = it->code;
        sign(state.line, initial_code,
             c.instruments.ibis_target_only == initial_code);
      }
    }
    if (host.schedule && !host.schedule->stops.empty())
      stop(0);
    const auto &instruments = c.instruments;
    const bool battery_only =
        instruments.battery_only &&
        uses("trigger:cp_batterietrennschalter_toggle",
             "cp_schluessel_trans") &&
        uses("trigger:cp_batterietrennschalter_toggle",
             "elec_busbar_main_sw") &&
        uses("macro:cockpitlights_frame", "cockpit_light_batterie") &&
        uses("macro:cockpitlights_frame", "cockpit_light_masterfailure");
    if (c.auto_start && !state.engine_on && start(battery_only)) {
      // The stock key powers the panel and selects its backlight.
      // Let the installed scripts calculate the battery voltage,
      // warning lamps, needle angles and key animation as usual.
      if (instruments.parking_lights &&
          uses("trigger:kw_standlicht_toggle", "cp_schluessel_rot") &&
          vars["cp_schluessel_rot"] == 0)
        pulse("kw_standlicht_toggle");
      if (battery_only && instruments.fuel_litres) {
        const auto capacity = workshop.snapshot().capacity;
        if (*instruments.fuel_litres <= capacity)
          workshop.set_fraction(*instruments.fuel_litres / capacity);
      }
      // A service-ready vehicle already has air in the reservoirs.
      // Only seed known MAN circuits that its own init block created.
      for (auto &[name, pressure] : vars) {
        if (name.starts_with("bremse_p_tank0") ||
            name.starts_with("bremse_p_leitung0"))
          pressure = 900000;
        else if (name.starts_with("bremse_p_balg_"))
          pressure = 460000;
        else if (name == "vorratsdruck_kreis1" || name == "vorratsdruck_kreis2")
          pressure = 9;
      }
      // Settle the installed electrical and pneumatic scripts while
      // parked, before advancing the user's clock or attaching audio.
      for (int i = 0; i < 200 + starter_wait; ++i)
        tick({}, true);
      prepare_dispatcher();
      panel.warm_start(c, [this] { tick({}, true); });
      dynamics.place(c.position, c.heading);
      // Some controllers clear the selected route on their first
      // powered frame. Reapply the same timetable after that reset.
      if (initial_code >= 0 &&
          (vars["ibis_routeindex"] < 0 || efad_printer ||
           vars["ibis_terminuscode"] != static_cast<float>(initial_code))) {
        sign(state.line, initial_code,
             instruments.ibis_target_only == initial_code);
        if (!host.schedule->stops.empty())
          stop(0);
      }
    }
    // Artificial warm-up ticks run in dry air. Initialize each layer
    // afterwards so only real ticks and the wipers can clear the glass.
    if (instruments.rain) {
      const auto &rain = *instruments.rain;
      auto seed = [&](const char *name, float value) {
        if (uses("macro:rain_frame", name))
          vars[name] = value;
      };
      seed("rain_window_front_wetness", rain.front);
      seed("rain_window_norm_wetness", rain.normal);
      seed("rain_window_wiped_wetness", rain.wiped);
    }
    clocks();
    if (c.auto_start && state.traction_ready && !state.manual)
      launch = std::make_unique<Config>(c);
  }

  bool run(const std::string &name) {
    if (!program.blocks.contains(name))
      return false;
    // Some {init} scripts enumerate 10,000 Hof entries through macros.
    // Keep a separate bounded startup allowance and the lower frame cap.
    vm.run(program, name, name == "init" ? 8000000 : 1000000);
    return true;
  }

  bool trigger(std::string_view name) {
    auto entry = key(name);
    if (!entry.starts_with("trigger:"))
      entry.insert(0, "trigger:");
    return run(entry);
  }

  bool pulse(std::string_view name) {
    if (!trigger(name))
      return false;
    trigger(std::string(name) + "_off");
    return true;
  }

  // Inspect the compiled control definitions. Several electrical scripts
  // bind the same control names to opposite directions of a stepped key.
  bool uses(const char *block, std::string_view id) const {
    const auto it = program.blocks.find(block);
    return it != program.blocks.end() &&
           std::ranges::any_of(
               it->second.instructions,
               [id](const Instruction &op) { return op.name == id; });
  }

  bool enabled(const char *id) const {
    const auto it = program.constants.find(id);
    return it != program.constants.end() && it->second != 0;
  }

  void controls() {
    efad_printer = uses("macro:efad_frame", "efad_int_linie") &&
                   uses("macro:efad_frame", "ziel_aktuell");
    atron_printer = uses("macro:atron_frame", "atron_laststop") &&
                    uses("macro:atron_frame", "atron_stop");
    explicit_ibis_step = uses("trigger:ibis_vor", "index_przystanek") &&
                         uses("trigger:ibis_vor", "index_busstop_last") &&
                         uses("trigger:ibis_vor", "drzwi_pootwarciu");
    tt_stop_index = uses("macro:ibis_frame", "ibis_ttbusstop");
    last_stop_name = uses("macro:ibis_frame", "ibis_lastannouncementplayed");
    std::array<bool, stop_speakers.size()> present{};
    for (const auto &[name, block] : program.blocks) {
      for (const auto &op : block.instructions) {
        if (op.kind != Instruction::Kind::SoundFile)
          continue;
        for (std::size_t i = 0; i < present.size(); ++i)
          if (op.name == stop_speakers[i])
            present[i] = true;
      }
    }
    for (std::size_t i = 0; i < present.size(); ++i)
      if (present[i]) {
        if (!stop_triggers.empty())
          stop_triggers += ',';
        stop_triggers += stop_speakers[i];
      }
    separate_starter =
        !program.blocks.contains("trigger:kw_m_enginestart") &&
        program.blocks.contains("trigger:kw_m_engine_startbutton");
    legacy_selector = !program.blocks.contains("trigger:automatic_d") &&
                      program.blocks.contains("trigger:kw_a_d");
    removable_key =
        uses("trigger:cp_batterietrennschalter_toggle", "key_inout");
    serial_hybrid =
        uses("trigger:kw_m_enginestart", "engine_standby_serialhybrid");
    elfa_drive = uses("trigger:kw_m_enginestart", "elfa2_initialised");
    isam_drive = uses("macro:antrieb_frame", "isam_engineenabled") &&
                 uses("macro:antrieb_frame", "emotor_power");
    delayed_power =
        uses("trigger:cp_batterietrennschalter_toggle", "elec_startuptimer");
    // Some door controllers calculate a shared permission in their frame;
    // others gate the opening macro directly on the parking brake switch.
    const bool safe_door_parking =
        uses("macro:door_frame", "safe_door_opening") &&
        uses("macro:door_frame", "bremse_feststell_sw");
    front_parking = enabled("fdoor_handbrakerequired") ||
                    (safe_door_parking &&
                     uses("trigger:bus_doorfront0", "safe_door_opening"));
    rear_parking = uses("macro:trg_bus_dooraft", "bremse_feststell_sw") ||
                   (safe_door_parking &&
                    uses("trigger:bus_doorfront1", "safe_door_opening")) ||
                   (uses("macro:door_frame", "door_canopenmidrear") &&
                    uses("macro:door_frame", "bremse_feststell"));
    station_interlock = uses("macro:door_frame", "stationbrake") &&
                        uses("macro:door_frame", "depressbrake") &&
                        uses("macro:door_frame", "is_scania") &&
                        uses("macro:door_frame", "brake") &&
                        uses("macro:door_frame", "antrieb_getr_gangwahl");
    // Other door packs encode the handbrake in the opening predicate
    // without a named constant. Require a positive AND gate, not just a
    // reference to the variable (e.g. a lamp or a release interlock).
    if (const auto block = program.blocks.find("trigger:bus_doorfrontopen");
        block != program.blocks.end()) {
      const auto &ops = block->second.instructions;
      using K = Instruction::Kind;
      for (std::size_t i = 1; i < ops.size(); ++i)
        if (ops[i - 1].kind == K::Load &&
            ops[i - 1].name == "bremse_feststell" &&
            ops[i].kind == K::Builtin && ops[i].op == Op::And)
          front_parking = true;
    }
    if (uses("macro:antrieb_frame", "antrieb_getr_forwardgearengaged")) {
      pedal_interlock =
          enabled("antrieb_gear_engageonlywhenbrakesapplied") &&
          uses("macro:antrieb_frame",
               "antrieb_gear_engageonlywhenbrakesapplied") &&
          uses("macro:antrieb_frame", "antrieb_getr_gangwahlzeitpunkt") &&
          uses("macro:antrieb_frame", "antrieb_getr_gangwahl") &&
          uses("macro:antrieb_frame", "brake");
      // Some gearboxes require both the pedal and the handbrake
      // during the initial shift delay. A later test for the switch
      // by itself may merely request neutral at a stop.
      const auto &ops = program.blocks.at("macro:antrieb_frame").instructions;
      using K = Instruction::Kind;
      for (std::size_t i = 2; i < ops.size(); ++i)
        if (ops[i - 2].kind == K::Load &&
            ops[i - 2].name == "bremse_feststell_sw" &&
            ops[i - 1].kind == K::Number && ops[i - 1].number == 0 &&
            ops[i].kind == K::Builtin && ops[i].op == Op::Gt)
          park_interlock = true;
    }
    if (uses("trigger:cp_batterietrennschalter_toggle", "startmode") &&
        uses("trigger:kw_m_enginestart", "startmode")) {
      start_mode = 3;
      const auto &code =
          program.blocks.at("trigger:cp_batterietrennschalter_toggle")
              .instructions;
      for (std::size_t i = 1; i < code.size(); ++i)
        if (code[i].kind == Instruction::Kind::Builtin &&
            code[i].op == Op::Min &&
            code[i - 1].kind == Instruction::Kind::Number &&
            code[i - 1].number == 4)
          start_mode = 4;
      abs_test = uses("macro:dostartuplogic", "waittostartactive");
    }
    standby_start = uses("trigger:kw_m_enginestart", "engine_standby");
    aux_start = uses("trigger:kw_m_enginestart", "elec_busbar_aux_sw");
    rotary_key =
        uses("trigger:kw_m_enginestart", "c2_cp_zuendschluessel_rot_pos");
    electric_key =
        uses("trigger:cp_batterietrennschalter_toggle", "kluczyk_rotate") &&
        uses("trigger:kw_m_enginestart", "kluczyk_rotate");
    timed_key = uses("trigger:kw_m_enginestart", "cockpit_schluesselzeit");
    two_press = uses("trigger:kw_m_enginestart", "cp_taster_anlasser") &&
                uses("trigger:kw_m_enginestart", "cockpit_gangn") &&
                !standby_start;
    // Some key switches move down one notch on the same control that
    // starts the engine. Only select these when the trigger contains
    // the corresponding switch logic. A plain starter cannot stop it.
    if (start_mode || rotary_key || electric_key || elfa_drive)
      shutdown_control = "kw_m_enginestart";
    else if (!program.blocks.contains("trigger:kw_m_engineshutdown")) {
      if (program.blocks.contains("trigger:kw_m_engine_stopbutton"))
        shutdown_control = "kw_m_engine_stopbutton";
      else if (uses("trigger:kw_m_enginestart", "cp_schluessel_rot_mode") ||
               (uses("trigger:kw_m_enginestart", "key_mode") &&
                uses("trigger:kw_m_enginestart", "engine_injection_on")) ||
               (timed_key &&
                uses("trigger:kw_m_enginestart", "cp_switch_main_rot")))
        shutdown_control = "kw_m_enginestart";
    }
    timed_shutdown =
        shutdown_control == "kw_m_engineshutdown" &&
        uses("trigger:kw_m_engineshutdown", "engine_stoptimer") &&
        uses("trigger:kw_m_engineshutdown_off", "engine_stoptimer");
    if (uses("trigger:clever_click_11", "driver_id") &&
        uses("trigger:clever_click_11", "driver_pin")) {
      for (std::size_t i = 0; i < dispatcher_fields.size(); ++i) {
        const auto it =
            program.constants.find(i == 0 ? "driver_id" : "driver_pin");
        if (it == program.constants.end())
          continue;
        const auto value = it->second;
        if (std::isfinite(value) && value >= 0 && value <= 999999 &&
            std::trunc(value) == value)
          dispatcher_fields[i] = std::to_string(static_cast<int>(value));
      }
    }
    button_front = uses("trigger:bus_doorfront0", "door_tuertaster1");
    timed_middle_door = uses("trigger:bus_doorfront1", "startmiddooropentimer");
    timed_door_buttons = uses("trigger:bus_doorfront0", "startdooropentimer") &&
                         uses("macro:door_frame", "dooropentimer") &&
                         uses("macro:door_frame", "doorclosetimer");
    rear_parking =
        rear_parking ||
        (timed_middle_door && uses("macro:door_frame", "bremse_feststell") &&
         uses("macro:door_frame", "startmiddooropentimer"));
    // A script-driven 256 by 256 alpha transfer invokes the pixel
    // callback 65,536 times in a single redraw of the destination sign.
    if (program.blocks.contains("macro:rhlib_draw_transmap"))
      frame_budget = 12000000;

    if (uses("trigger:bus_doorfront0", "cp_doorhandle"))
      layout = Doors::Lever;
    else if (uses("trigger:bus_dooraft", "cp_btn_doors_openall_pressed"))
      layout = Doors::All;
    else if (!program.blocks.contains("trigger:bus_doorfront0") &&
             uses("trigger:bus_doorfront1", "trg_bus_doorfront0open") &&
             program.blocks.contains("trigger:bus_doorallopen") &&
             program.blocks.contains("trigger:bus_doorallclose"))
      layout = Doors::AllClose;
    else if (uses("trigger:bus_doorfront0", "cockpit_tuertaster1_frame") &&
             uses("trigger:bus_doorfront1", "var_doorusage"))
      layout = Doors::Vdv;
    else if (uses("trigger:bus_doorfront0", "door_memory0"))
      layout = Doors::Remember;
    else if (uses("trigger:bus_doorfront1", "cp_tuerfreigabe_sw") &&
             program.blocks.contains("trigger:cp_tuerfreigabe_toggle"))
      layout = Doors::EnableAft;
    else if (uses("trigger:bus_door_all_close", "doortarget_0") &&
             uses("trigger:bus_dooraftclose", "doortarget_23"))
      layout = Doors::Separate;
    else if ((!program.blocks.contains("trigger:bus_dooraft") ||
              uses("trigger:bus_dooraft", "kneel_mode")) &&
             uses("trigger:bus_doorfront0", "trg_bus_doorfront0") &&
             uses("trigger:bus_doorfront0", "trg_bus_doorfront1") &&
             uses("trigger:bus_doorfront1", "trg_bus_doorfront0") &&
             uses("trigger:bus_doorfront1", "trg_bus_doorfront1"))
      layout = Doors::Single;
    else if (safe_door_parking &&
             uses("trigger:bus_doorfront0", "safe_door_opening") &&
             (!program.blocks.contains("trigger:bus_doorfront1") ||
              program.blocks.at("trigger:bus_doorfront1")
                  .instructions.empty()) &&
             (!program.blocks.contains("trigger:bus_dooraft") ||
              uses("trigger:bus_dooraft", "kneel_mode")))
      layout = Doors::FrontOnly;
    else if (rotary_key)
      layout = Doors::Rotary;
    else if (electric_key)
      layout = Doors::Electric;
    else if (program.constants.contains("mdoor_available"))
      layout = Doors::Master;
    else if (uses("trigger:bus_dooraft", "alldoormanual"))
      layout = Doors::Selectable;
    else if (uses("trigger:bus_dooraft", "trg_bus_dooraft45"))
      layout = Doors::ManualAft;
    else if (uses("trigger:bus_dooraft", "trg_bus_dooraftclose") ||
             enabled("manualbackdoor"))
      layout = Doors::DriverAft;
    else if (uses("macro:trg_bus_doorfront1", "doortarget_11"))
      layout = Doors::Coach;
    else if (uses("trigger:bus_doorfront1", "cp_btn_doors_rear_pressed"))
      layout = Doors::Pair;
    else if (program.blocks.contains("trigger:bus_doorfront0") &&
             !program.blocks.contains("trigger:bus_doorfront1") &&
             !program.blocks.contains("trigger:bus_dooraft"))
      layout = Doors::FrontOnly;
    else if (uses("trigger:bus_doorfront1", "trg_bus_doorback23") ||
             (uses("trigger:bus_doorfront1", "trg_bus_dooraft23") &&
              !uses("trigger:bus_doorfront1", "door_needs_stopbrake")))
      layout = Doors::Pair;
    else if (combined_doors() &&
             !program.blocks.contains("trigger:bus_dooraft"))
      layout = uses("trigger:bus_doorfront1", "trg_bus_doorfront0")
                   ? Doors::Single
                   : Doors::Pair;
    direct_front_stop_brake =
        (layout == Doors::Pair || layout == Doors::EnableAft) &&
        uses("trigger:bus_doorfront0", "bremse_halte_sw") &&
        uses("trigger:bus_doorfront0", "bremse_halte") &&
        uses("trigger:bus_doorfront0", "door_needs_stopbrake") &&
        uses("trigger:bus_dooraft", "trg_bus_dooraft") &&
        uses("macro:trg_bus_dooraft", "bremse_halte_sw");
    rear_release_switch = layout == Doors::ManualAft &&
                          uses("trigger:bus_doorfront1", "door_20h_sw") &&
                          uses("trigger:bus_dooraft", "door_20h_sw") &&
                          uses("macro:trg_bus_20h-switch", "door_20h_sw");
  }

  std::string_view starter() const {
    if (separate_starter)
      return "kw_m_engine_startbutton";
    return start_mode || electric_key ? "cp_batterietrennschalter_toggle"
                                      : "kw_m_enginestart";
  }

  Ignition key_state() const {
    const auto sample = [&](const char *name, float fallback = 0.f) {
      const auto it = vm.locals.find(name);
      return it != vm.locals.end() && std::isfinite(it->second) ? it->second
                                                                : fallback;
    };
    const auto bar = [&](const char *pa, const char *direct) {
      const float pressure = sample(pa, -1);
      if (pressure >= 0)
        return pressure / 100000;
      const float value = sample(direct, -1);
      return value >= 0 ? value : -1.f;
    };
    Ignition status;
    status.starting = starter_timer >= 0;
    status.stopping = shutdown_timer >= 0;
    status.holding = starter_timer > 30;
    status.powered =
        sample(elfa_drive ? "elec_busbar_ignition" : "elec_busbar_main") > .3f;
    status.elapsed =
        dt * static_cast<float>(status.starting   ? starter_timer + starter_wait
                                : status.stopping ? shutdown_timer
                                                  : 0);
    status.starter_delay =
        dt * static_cast<float>(status.starting && !status.holding
                                    ? starter_timer + starter_wait
                                    : starter_delay);
    status.pressure_1_bar = bar("bremse_p_tank01", "vorratsdruck_kreis1");
    status.pressure_2_bar = bar("bremse_p_tank02", "vorratsdruck_kreis2");
    return status;
  }

  void release(std::string_view control) {
    trigger(std::string(control) + "_off");
  }

  bool start(bool battery_only = false) {
    if (state.traction_ready || starter_timer >= 0 || shutdown_timer >= 0 ||
        state.gear != Gear::Neutral ||
        (!separate_starter &&
         !program.blocks.contains("trigger:kw_m_enginestart")))
      return false;
    auto &v = vm.locals;
    if (removable_key && v["key_inout"] == 0)
      pulse("key_inout");
    if (elfa_drive) {
      if (v["cockpit_sw_master"] == 0)
        pulse("cp_batterietrennschalter_toggle");
      if (v["cockpit_sw_ignition"] == 0)
        pulse("kw_m_enginestart");
    } else if (start_mode) {
      for (int i = 1; i < start_mode &&
                      v["startmode"] < static_cast<float>(start_mode - 1);
           ++i)
        pulse("cp_batterietrennschalter_toggle");
    } else if (rotary_key) {
      for (int i = 0; i < 3 && v["c2_cp_zuendschluessel_rot_pos"] < 2; ++i)
        pulse("cp_batterietrennschalter_toggle");
    } else if (electric_key) {
      for (int i = 0; i < 3 && v["kluczyk_rotate"] < .8f; ++i)
        pulse("cp_batterietrennschalter_toggle");
    } else if (v["elec_busbar_main_sw"] == 0 &&
               !pulse("cp_batterietrennschalter_toggle")) {
      v["cp_schluessel_trans"] = 1;
      pulse("kw_batterietrennschalter");
    }
    if (!battery_only)
      starter_wait = starter_timer = starter_delay = 0;
    return true;
  }

  void ignition() {
    if (starter_timer >= 0) {
      auto &v = vm.locals;
      if (starter_timer == 30) {
        if (aux_start && v["elec_busbar_aux_sw"] == 0 &&
            v["elec_busbar_main"] > .3f)
          pulse("kw_m_enginestart");
        const bool test =
            start_mode && (v["waittostart"] > 0 ||
                           (abs_test && (v["waittostartactive"] > 0 ||
                                         v["bremse_abs_selftest"] > 0)));
        const bool key_delay =
            timed_key && v["globaltimer"] - v["cockpit_schluesselzeit"] <= 3.1f;
        const bool power_delay =
            (delayed_power && v["elec_startuptimer"] > 0) ||
            (elfa_drive && v["elfa2_powered"] == 0);
        if ((test || key_delay || power_delay ||
             (aux_start && v["screen_booted"] == 0)) &&
            starter_wait < 3000) {
          ++starter_wait;
          return;
        }
        starter_delay = starter_timer + starter_wait;
        trigger(starter());
      }
      if (two_press && starter_timer == 80 && v["cp_taster_anlasser"] == 0.5f &&
          !state.engine_on) {
        release(starter());
        trigger(starter());
      }
      if (standby_start && starter_timer > 30 &&
          v["cp_taster_anlasser"] == 0.5f && !state.engine_on) {
        if (v[serial_hybrid ? "engine_standby_serialhybrid"
                            : "engine_standby"] > 0) {
          release(starter());
          trigger(starter());
        } else if (starter_wait < 1500) {
          ++starter_wait;
          return;
        }
      }
      if (++starter_timer >= 165) {
        release(starter());
        starter_timer = -1;
      }
    }
    if (shutdown_timer >= 0 && ++shutdown_timer >= 90) {
      // C200/C400 cancel the pending stop on release. Wait until
      // their countdown has completed, with a 60 s fault ceiling.
      if (timed_shutdown && vm.locals["engine_stoptimer"] > 0 &&
          shutdown_timer < 3000)
        return;
      release(shutdown_control);
      shutdown_timer = -1;
    }
  }

  // Chicago transmission control reads clever_logged_in. Operate the
  // actual keypad with the two fictional fields from the installed
  // scenario. The dispatcher alone accepts them and advances the UI.
  bool dispatcher_key(char digit) {
    const int keynum =
        digit - '0' + (digit >= '5' ? 1 : 0); // key 5 is backspace
    return pulse("clever_click_" + std::to_string(keynum));
  }

  void prepare_dispatcher() {
    for (std::size_t pass = 0; pass < dispatcher_fields.size(); ++pass) {
      const auto &text = dispatcher_fields[pass];
      if (text.empty())
        return;
      if (vm.locals["clever_screen"] != static_cast<float>(pass))
        return;
      if (static_cast<float>(text.size()) > vm.locals["clever_input_max"])
        return;
      for (char c : text)
        if (!dispatcher_key(c))
          return;
      if (!pulse("clever_click_11"))
        return;
      for (int i = 0; i < 60; ++i)
        tick({}, true);
    }
  }

  // During a live start never run extra ticks or overwrite a driver's
  // entry. Wait for each screen and space switch sounds by at least 0.1 s.
  void dispatcher_frame() {
    if (--dispatcher_ticks % 5 != 0 || !dispatcher_ticks)
      return;
    const auto &text = dispatcher_fields[dispatcher_page];
    auto &v = vm.locals;
    if (v["clever_logged_in"] != 0 || std::abs(state.speed) > .1f ||
        !state.parking_brake) {
      dispatcher_ticks = 0;
      return;
    }
    if (v["clever_on"] == 0 ||
        v["clever_screen"] != static_cast<float>(dispatcher_page) ||
        v["clever_input_max"] < static_cast<float>(text.size()))
      return;
    if (vm.string_vars["clever_input"].size() != dispatcher_digit) {
      dispatcher_ticks = 0;
      return;
    }
    if (dispatcher_digit < text.size()) {
      if (!dispatcher_key(text[dispatcher_digit++]))
        dispatcher_ticks = 0;
      return;
    }
    dispatcher_digit = 0;
    if (!pulse("clever_click_11") ||
        ++dispatcher_page == dispatcher_fields.size())
      dispatcher_ticks = 0;
  }

  bool select(Gear gear) {
    if (legacy_selector)
      return pulse(gear == Gear::Drive     ? "kw_a_d"
                   : gear == Gear::Reverse ? "kw_a_r"
                                           : "kw_a_n");
    return pulse(gear == Gear::Drive     ? "automatic_d"
                 : gear == Gear::Reverse ? "automatic_r"
                                         : "automatic_n");
  }

  bool choose(Gear gear) {
    if (state.manual)
      return shift(gear == Gear::Drive ? 1 : gear == Gear::Reverse ? -1 : 0);
    if (gear == state.gear &&
        (gear != Gear::Drive || !equipment.snapshot().range))
      return true;
    if (gear != Gear::Neutral) {
      if (starter_timer >= 0 || shutdown_timer >= 0 || !state.traction_ready)
        return false;
      if ((gear == Gear::Reverse && state.speed > 0.2f) ||
          (gear == Gear::Drive && state.speed < -0.2f))
        return false;
      if (state.gear != gear && state.gear != Gear::Neutral &&
          !select(Gear::Neutral))
        return false;
    }
    parking_release = 0;
    const bool accepted = select(gear);
    refresh();
    return accepted && state.gear == gear &&
           (gear != Gear::Drive || !equipment.snapshot().range);
  }

  bool shift(int gear) {
    if (!state.manual || gear < -1 || gear > 6)
      return false;
    if (gear == state.manual_gear)
      return true;
    if (gear != 0 &&
        (state.clutch <= .8f || starter_timer >= 0 || shutdown_timer >= 0 ||
         (gear < 0 && state.speed > .2f) || (gear > 0 && state.speed < -.2f)))
      return false;
    const auto name = gear < 0    ? "kw_s_r"
                      : gear == 0 ? "kw_s_n"
                                  : "kw_s_" + std::to_string(gear);
    // The unsuffixed selectors latch. The *_fest_off blocks belong to
    // a spring-return physical shifter and would immediately deselect.
    if (!trigger(name))
      return false;
    refresh();
    return state.manual_gear == gear;
  }

  bool parking() {
    if (parking_release) {
      parking_release = 0;
      return true;
    }
    if (park_interlock && state.parking_brake && state.gear != Gear::Neutral &&
        state.brake > .1f && state.transmission_gear == 0) {
      parking_release = 100;
      return true;
    }
    return pulse("parking_brake_toggle");
  }

  void identify_doors(const std::filesystem::path &path) {
    if (!has_rear_door())
      return;
    door_count = 2;
    try {
      const auto file = std::filesystem::absolute(path);
      const auto map =
          passengers::Layout::linked(Content(file.parent_path()), file)
              .door_map();
      if (!map.empty())
        door_count = std::clamp(*std::max_element(map.begin(), map.end()),
                                std::size_t{1}, openings.size());
    } catch (const std::runtime_error &) {
      // A player script can be driven without passenger path files.
      // In that case offer only its conventional front/rear controls.
    }
  }

  bool powered_doors() {
    return std::abs(state.speed) <= .35f &&
           vm.locals[elfa_drive ? "elec_busbar_ignition" : "elec_busbar_main"] >
               .3f;
  }

  static const std::string &request_key(std::size_t slot) {
    static const auto keys = [] {
      std::array<std::string, 16> result;
      for (std::size_t i = 0; i < 8; ++i) {
        result[i] = "pax_entry" + std::to_string(i) + "_req";
        result[8 + i] = "pax_exit" + std::to_string(i) + "_req";
      }
      return result;
    }();
    return keys[slot];
  }

  bool request(std::size_t lane, bool exit) {
    if (lane >= 8)
      return false;
    const auto slot = lane + (exit ? 8u : 0u);
    vm.locals[request_key(slot)] = 1;
    passenger_requests |= static_cast<std::uint16_t>(1u << slot);
    return true;
  }

  bool individual(std::string_view id) {
    if (id.size() != 6 || !id.starts_with("door_") || id[5] < '1' ||
        id[5] > '5')
      return false;
    const auto n = static_cast<std::size_t>(id[5] - '0');
    if (n > door_count || !powered_doors())
      return false;
    if (n == 1 || door_count == 2)
      return door(n == 2);
    auto &v = vm.locals;
    const auto manual = "bus_doorfront" + std::to_string(n - 1);
    const auto suffix = n == 2 ? std::string{} : "_" + std::to_string(n - 1);
    const auto engage_stop = [&] {
      if (v["bremse_halte_sw"] == 0)
        stop_switch = pulse("bus_dooraft");
      // An automatic door needs at least one frame to consume the
      // request and transfer it to the pneumatic or electric latch.
      if (stop_switch)
        stop_wait = 25;
    };
    switch (layout) {
    case Doors::Selectable:
      if (v["alldoormanual"] == 2)
        return pulse(manual);
      engage_stop();
      if (!pulse("bus_doorfront" + std::to_string(n)))
        return false;
      if (v["alldoormanual"] == 0 && v["door_handsteuerung" + suffix] != 0)
        pulse("door_haltewunsch" + suffix);
      return true;
    case Doors::ManualAft:
      if (uses("trigger:bus_doorfront1", "combinedbackdoors") &&
          v["combinedbackdoors"] != 0)
        return false;
      return pulse(manual);
    case Doors::All: {
      const bool front = v["doortarget_01"] != 0;
      const bool middle = v["doortarget_23"] != 0;
      const bool back = v["doortarget_4"] != 0;
      if (n == 2 ? middle : back)
        return pulse(n == 2 ? "cp_btn_doors_closemiddle"
                            : "cp_btn_doors_closerear");
      if (!pulse("bus_dooraft"))
        return false;
      if (!front)
        pulse("cp_btn_doors_closefront");
      if (n != 2 && !middle)
        pulse("cp_btn_doors_closemiddle");
      if (n != 3 && !back)
        pulse("cp_btn_doors_closerear");
      return true;
    }
    case Doors::Master:
      return pulse(n == 2 ? "bus_doorfront1" : "bus_dooraft");
    case Doors::Electric:
    case Doors::Vdv:
      if (layout == Doors::Electric || v["var_doorusage"] == 2 ||
          (n == 2 && v["vehicletype"] > 1 && v["var_doorusage"] == 0)) {
        if (n == 2)
          return press_door(true);
        if (!trigger(manual))
          return false;
        extra_buttons[n - 3] = 5;
        return true;
      }
      [[fallthrough]];
    case Doors::StopBrake:
      // Button requests open one door only. These scripts close on
      // their own clear-threshold timers. Never force leaf positions.
      if (openings[n - 1] > .05f)
        return true;
      if (!program.blocks.contains("trigger:door_haltewunsch" + suffix))
        return false;
      engage_stop();
      return pulse("door_haltewunsch" + suffix);
    default:
      return false;
    }
  }

  bool door(bool rear) {
    if (!powered_doors())
      return false;
    auto &v = vm.locals;
    if (timed_door_buttons) {
      if (rear && !timed_middle_door)
        return false;
      const bool closing =
          rear ? state.door_rear > .05f : state.door_front > .05f;
      const bool second = rear || (!timed_middle_door && closing);
      auto &held = second ? rear_button : front_button;
      // The authored button release cancels an unfinished timer. Hold
      // through the full opening or closing threshold at the native rate.
      if (held)
        return true;
      if (!trigger(second ? "bus_doorfront1" : "bus_doorfront0"))
        return false;
      held = closing ? 60 : 20;
      return true;
    }
    // Direct front buttons on these controllers still require the stop
    // brake relay to engage before the button can reach the door macro.
    if (!rear && direct_front_stop_brake && v["bremse_halte_sw"] == 0 &&
        v["bremse_halte"] == 0) {
      if (!pulse("bus_dooraft"))
        return false;
      stop_switch = pending_front = true;
      stop_wait = 25;
      return true;
    }
    if (rear && rear_release_switch && v["door_20h_sw"] == 0) {
      if (!pulse("bus_20h-switch") || v["door_20h_sw"] == 0)
        return false;
      auto_rear_release = true;
    }
    switch (layout) {
    case Doors::FrontOnly:
      return !rear && pulse("bus_doorfront0");
    case Doors::Separate:
      if (rear)
        return pulse(v["doortarget_23"] != 0 ? "bus_dooraftclose"
                                             : "bus_dooraft");
      return pulse(v["doortarget_0"] != 0 || v["doortarget_1"] != 0
                       ? "bus_door_all_close"
                       : "bus_doorfront1");
    case Doors::EnableAft:
      if (!rear)
        return pulse("bus_doorfront0");
      if (v["cp_tuerfreigabe_sw"] == 0 && !pulse("cp_tuerfreigabe_toggle"))
        return false;
      return pulse("bus_doorfront1");
    case Doors::Remember:
      if (rear)
        return pulse("bus_doorfront1");
      if (deferred_front ||
          (v["doortarget_0"] != 0 && v["doortarget_23"] == 0 &&
           state.door_rear > .05f)) {
        deferred_front = deferred_front ? 0 : 300;
        return true;
      }
      return pulse("bus_doorfront0");
    case Doors::Vdv: {
      if (!rear)
        return press_door(false);
      const bool manual = v["var_doorusage"] == 2;
      const bool pair = v["vehicletype"] > 1 && v["var_doorusage"] == 0;
      if (manual || pair)
        press_door(true);
      if (manual) {
        trigger("bus_doorfront2");
        trigger("bus_doorfront3");
        return true;
      }
      if (!pulse("bus_dooraft"))
        return false;
      if (v["bremse_halte_sw"] != 0) {
        if (!pair)
          pulse("door_haltewunsch");
        pulse("door_haltewunsch_2");
        pulse("door_haltewunsch_3");
      }
      return true;
    }
    case Doors::Lever: {
      const float handle = v["cp_doorhandle"];
      const bool front_open = handle > 0,
                 rear_enabled = handle < 0 || handle > .75f;
      const bool front = rear ? front_open : !front_open;
      const bool back = rear ? !rear_enabled : rear_enabled;
      const auto control = front && back ? "bus_dooraft"
                           : front       ? "bus_doorfront0"
                           : back        ? "bus_doorfront1"
                           : front_open  ? "bus_doorfront0"
                                         : "bus_doorfront1";
      if (!pulse(control))
        return false;
      if (rear && back)
        pulse("dooraft_click");
      return true;
    }
    case Doors::All: {
      const bool front = v["doortarget_01"] != 0;
      const bool back = v["doortarget_23"] != 0 || v["doortarget_4"] != 0;
      const auto shut_rear = [&] {
        const bool middle = pulse("cp_btn_doors_closemiddle");
        return pulse("cp_btn_doors_closerear") || middle;
      };
      if (rear ? back : front)
        return rear ? shut_rear() : pulse("cp_btn_doors_closefront");
      if (!pulse("bus_dooraft"))
        return false;
      if (rear && !front)
        pulse("cp_btn_doors_closefront");
      if (!rear && !back)
        shut_rear();
      return true;
    }
    case Doors::AllClose:
      if ((rear ? state.door_rear : state.door_front) > .05f) {
        if (uses("macro:trg_bus_doorallclose", "door_bell") &&
            v["door_bell"] == 0)
          return pulse("bell");
        return pulse("bus_doorallclose");
      }
      return pulse(rear ? "bus_doorallopen" : "bus_doorfront1");
    case Doors::Electric:
      return press_door(rear);
    case Doors::Master:
      if (rear) {
        bool pressed = enabled("mdoor_available") && pulse("bus_doorfront1");
        if (enabled("bdoor_available"))
          pressed = pulse("bus_dooraft") || pressed;
        return pressed;
      }
      return pulse(enabled("fdoor_seperate_triggers") &&
                           !enabled("mdoor_available") &&
                           v["doortarget_01"] != 0
                       ? "bus_doorfront1"
                       : "bus_doorfront0");
    case Doors::Single:
      return !rear && pulse(v["doortarget_0"] != 0 || v["doortarget_1"] != 0
                                ? "bus_doorfront1"
                                : "bus_doorfront0");
    case Doors::Pair:
    case Doors::Coach:
    case Doors::Rotary:
      return pulse(rear ? "bus_doorfront1" : "bus_doorfront0");
    case Doors::DriverAft: {
      if (rear)
        return pulse("bus_dooraft");
      const bool closing =
          v["doortarget_0"] != 0 &&
          uses("trigger:bus_doorfront0", "trg_front_door_all_close");
      const bool first = pulse("bus_doorfront0");
      if (!closing)
        pulse("bus_doorfront1");
      return first;
    }
    case Doors::ManualAft:
      if (rear && uses("trigger:bus_doorfront1", "combinedbackdoors") &&
          v["combinedbackdoors"] == 0)
        pulse("bus_doorfront1");
      return pulse(rear ? "bus_dooraft" : "bus_doorfront0");
    case Doors::Selectable:
      if (v["alldoormanual"] == 2)
        return pulse(rear ? "bus_dooraft" : "bus_doorfront0");
      if (rear && v["alldoormanual"] == 1)
        return pulse("bus_doorfront2");
      break;
    case Doors::StopBrake:
      break;
    }
    if (v["bremse_halte_sw"] == 0)
      stop_switch = pulse("bus_dooraft");
    if (!rear) {
      if (!program.blocks.contains("trigger:bus_doorfront0"))
        return false;
      pending_front = !pending_front;
      return true;
    }
    // On the combined layout the second button opens the rear leaves.
    if (combined_doors())
      return pulse("bus_doorfront1");
    if (layout == Doors::Selectable) {
      if (!pulse("bus_doorfront2"))
        return false;
      rear_hold = v["door_handsteuerung"] != 0;
      if (rear_hold)
        pulse("door_haltewunsch");
      return true;
    }
    if (rear_hold) {
      rear_hold = false;
      if (dynamics.trailer()) {
        pulse("cp_schalter_kinderwagen_2");
        pulse("cp_schalter_kinderwagen_3");
      }
      return pulse("cp_schalter_kinderwagen");
    }
    // A released automatic rear door can take several seconds to finish
    // its timer and travel. Repeated close requests must not latch it open.
    if (v["doortarget_23"] != 0 || state.door_rear > .05f)
      return true;
    rear_hold = pulse("cp_schalter_kinderwagen");
    if (dynamics.trailer()) {
      pulse("cp_schalter_kinderwagen_2");
      pulse("cp_schalter_kinderwagen_3");
      pulse("door_haltewunsch_2");
      pulse("door_haltewunsch_3");
    }
    return pulse("door_haltewunsch") || rear_hold;
  }

  bool combined_doors() const {
    return enabled("door_manbackdoorfrontdoorcombined");
  }

  bool has_rear_door() const {
    if (timed_door_buttons)
      return timed_middle_door;
    if (layout == Doors::Master)
      return enabled("mdoor_available") || enabled("bdoor_available");
    return layout != Doors::Single && layout != Doors::FrontOnly;
  }

  // Latching switches may consume the press during the next {frame}.
  // Hold these buttons for five fixed ticks before their release edge.
  bool press_door(bool rear) {
    if (!trigger(rear ? "bus_doorfront1" : "bus_doorfront0"))
      return false;
    (rear ? rear_button : front_button) = 5;
    return true;
  }

  void doors() {
    auto &v = vm.locals;
    if (stop_wait > 0)
      --stop_wait;
    for (std::size_t i = 0; i < extra_buttons.size(); ++i)
      if (extra_buttons[i] && --extra_buttons[i] == 0)
        release("bus_doorfront" + std::to_string(i + 2));
    if (front_button && --front_button == 0)
      release("bus_doorfront0");
    if (rear_button && --rear_button == 0) {
      release("bus_doorfront1");
      if (layout == Doors::Vdv && v["var_doorusage"] == 2) {
        release("bus_doorfront2");
        release("bus_doorfront3");
      }
    }
    if (deferred_front) {
      // The memory circuit can re-enable the front leaves while
      // the rear pair is closing. Wait for its actual position.
      if (v["doortarget_0"] == 0 || v["doortarget_23"] != 0 ||
          std::abs(state.speed) > .35f || --deferred_front == 0)
        deferred_front = 0;
      else if (state.door_rear < .05f) {
        pulse("bus_doorfront0");
        deferred_front = 0;
      }
    }
    if (pending_front && (v["bremse_halte"] != 0 || !stop_switch)) {
      pending_front = false;
      if (direct_front_stop_brake)
        door(false);
      else if (button_front)
        press_door(false);
      else {
        pulse("bus_doorfront0");
        if (!combined_doors())
          pulse("bus_doorfront1");
      }
    }
    if (stop_switch && !stop_wait && !pending_front && !front_button &&
        !rear_hold && v["doortarget_0"] == 0 && v["doortarget_1"] == 0 &&
        v["doortarget_23"] == 0 && v["doortarget_45"] == 0 &&
        v["doortarget_67"] == 0 && v["doortarget_89"] == 0 &&
        state.door_front < 0.02f && state.door_rear < 0.02f) {
      if (v["bremse_halte_sw"] != 0)
        pulse("bus_dooraft");
      stop_switch = false;
    }
    // Release only the door permission opened by the grouped control,
    // after the scripted targets and actual rear leaves are closed.
    if (auto_rear_release && v["doortarget_23"] == 0 &&
        v["doortarget_45"] == 0 && state.door_rear < .02f) {
      if (v["door_20h_sw"] != 0)
        pulse("bus_20h-switch");
      auto_rear_release = false;
    }
  }

  bool command(Action action) {
    switch (action) {
    case Action::StartEngine:
      if (!start())
        return false;
      if (!dispatcher_fields[0].empty() && !dispatcher_fields[1].empty()) {
        dispatcher_page = dispatcher_digit = 0;
        dispatcher_ticks = 500;
      }
      return true;
    case Action::StopEngine:
      if (shutdown_timer >= 0)
        return false;
      dispatcher_ticks = 0;
      if (starter_timer >= 0) {
        if (starter_timer > 30)
          release(starter());
        starter_timer = -1;
        if (!state.engine_on)
          return true;
      }
      if (!state.traction_ready && shutdown_control == "kw_m_enginestart")
        return false;
      if (!trigger(shutdown_control))
        return false;
      shutdown_timer = 0;
      return true;
    case Action::ToggleParkingBrake:
      return parking();
    case Action::ToggleDoorFront:
      return door(false);
    case Action::ToggleDoorRear:
      return door(true);
    case Action::DoorRequest:
      // Use a single authored passenger control. Some add-ons bind
      // the internal passenger button only. Pulsing StopBell as well
      // would ring twice on their following script frame.
      return pulse("door_haltewunsch") || pulse("int_haltewunsch") ||
             pulse("stopbell");
    case Action::HornOn:
      return trigger("horn");
    case Action::HornOff:
      return trigger("horn_off");
    case Action::ToggleHeadlights:
      // The MMC rotary switch uses separate upward and downward triggers.
      // The common toggle action must traverse the parking-light detent.
      if (uses("trigger:kw_scheinwerfer_toggle",
               "mmc_dashlightswitch_rot_mode") &&
          uses("trigger:kw_standlicht_toggle",
               "mmc_dashlightswitch_rot_mode")) {
        const bool off = vm.locals["mmc_dashlightswitch_rot_mode"] >= 2;
        const auto trigger_name =
            off ? "kw_standlicht_toggle" : "kw_scheinwerfer_toggle";
        const bool handled = pulse(trigger_name);
        if (handled && vm.locals["mmc_dashlightswitch_rot_mode"] == 1)
          pulse(trigger_name);
        return handled;
      }
      return pulse("kw_scheinwerfer_toggle");
    case Action::ToggleHighBeam:
      return pulse("kw_fernlicht_toggle");
    case Action::IndicatorLeft:
      return pulse("blinker_left_set");
    case Action::IndicatorRight:
      return pulse("blinker_right_set");
    case Action::IndicatorsOff:
      return pulse("blinker_off");
    case Action::ToggleHazards:
      return pulse("blinker_warn_toggle");
    case Action::WiperNext:
      return pulse("kw_wipermode_up");
    case Action::ToggleCabLight:
      return pulse("cp_fahrerlicht_toggle");
    case Action::ToggleInteriorLights:
      return pulse("cp_licht_unterdeck_toggle");
    case Action::NextStop:
      return advance_stop(true);
    case Action::PreviousStop:
      return advance_stop(false);
    }
    return false;
  }

  void refresh(bool after_frame = false) {
    auto &v = vm.locals;
    state.rpm = v["engine_n"];
    state.engine_on = v["engine_on"] > 0.5f;
    // Volvo ISAM can shut down its diesel while waiting to set off
    // electrically. ELFA2 has a distinct high-voltage drive bus.
    state.traction_ready =
        state.engine_on ||
        (isam_drive && v["isam_engineenabled"] > .5f && v["v_ishybrid"] > .5f &&
         v["startmode"] >= 2 && v["elec_busbar_main"] > .3f) ||
        (elfa_drive && v["elfa2_powered"] > .5f &&
         v["elfa2_initialised"] > .5f && v["elfa2_busbar_drive_v"] > 500);
    state.parking_brake = (v.contains("cockpit_parking_brake") &&
                                   v.contains("bremse_feststell_sw")
                               ? v["bremse_feststell_sw"]
                               : v["bremse_feststell"]) > 0.5f;
    state.headlights = v["lights_abbl"] > 0 || v["lights_fern"] > 0;
    state.indicator_left = v["lights_blinker_l"] > 0;
    state.indicator_right = v["lights_blinker_r"] > 0;
    state.stop_requested = v["haltewunsch"] > 0 || v["haltewunsch_2"] > 0 ||
                           v["haltewunsch_3"] > 0 || v["haltewunsch_4"] > 0 ||
                           (rotary_key && v["c2_cp_stop"] > 0) ||
                           (v.contains("stoprequest") && v["stoprequest"] > 0);
    state.door_front = axis(std::max(v["door_0"], v["door_1"]));
    state.door_rear = axis(std::max(v["door_2"], v["door_3"]));
    if (layout == Doors::Rotary) {
      state.door_front =
          axis(std::max(v["c2_tuer_1_v_pos"], v["c2_tuer_1_h_pos"]));
      state.door_rear =
          axis(std::max(v["c2_tuer_2_v_pos"], v["c2_tuer_2_h_pos"]));
    } else if (layout == Doors::Coach) {
      state.door_front = axis(v["door_0"]);
      state.door_rear = axis(std::max(v["door_1"], v["door_2"]));
    }
    openings[0] = state.door_front;
    openings[1] = state.door_rear;
    if (door_count >= 3)
      openings[2] = axis(std::max(v["door_4"], v["door_5"]));
    if (door_count >= 4)
      openings[3] = axis(std::max(v["door_6"], v["door_7"]));
    if (door_count >= 5)
      openings[4] = axis(std::max(v["door_8"], v["door_9"]));
    for (std::size_t n = 2; n < door_count; ++n)
      state.door_rear = std::max(state.door_rear, openings[n]);
    const auto selector = v.find(rotary_key ? "c2_getriebe_gangvorwahl"
                                            : "antrieb_getr_gangvorwahl");
    if (state.manual) {
      const auto choice = v["antrieb_getr_gang"];
      state.manual_gear =
          choice >= -1 && choice <= 6 ? static_cast<int>(choice) : 0;
      state.gear = state.manual_gear < 0   ? Gear::Reverse
                   : state.manual_gear > 0 ? Gear::Drive
                                           : Gear::Neutral;
      // The manual script indexes its ratio curve with the lever,
      // leaving the automatic current-gear variable untouched.
      if (after_frame)
        state.transmission_gear = state.manual_gear;
      return;
    } else if (elfa_drive) {
      const auto choice = v["zfgearselector_requestedgear"];
      state.gear = choice < 0   ? Gear::Reverse
                   : choice > 0 ? Gear::Drive
                                : Gear::Neutral;
    } else if (selector != v.end()) {
      state.gear = selector->second == 0   ? Gear::Reverse
                   : selector->second == 1 ? Gear::Neutral
                                           : Gear::Drive;
    }
    const float gear = isam_drive ? (v["antrieb_getr_forwardgearengaged"] > .5f
                                         ? v["antrieb_getr_gang"]
                                         : 0.f)
                                  : v["antrieb_getr_aktugang"];
    state.transmission_gear =
        gear >= -32 && gear <= 32 ? static_cast<int>(gear) : 0;
  }

  void calendar(std::chrono::year_month_day date) {
    using namespace std::chrono;
    if (!date.ok() || date.year() < year{1})
      throw std::invalid_argument("expected a valid Gregorian service date");
    const auto ordinal =
        (sys_days{date} - sys_days{date.year() / January / 1}).count() + 1;
    state.date = date;
    vm.system["day"] = static_cast<float>(static_cast<unsigned>(date.day()));
    vm.system["month"] =
        static_cast<float>(static_cast<unsigned>(date.month()));
    vm.system["year"] = static_cast<float>(static_cast<int>(date.year()));
    vm.system["dayofyear"] = static_cast<float>(ordinal);
  }

  void clocks() {
    // Count ticks from the last clock change. Adding 0.02 repeatedly
    // can leave a full day's time just below the midnight boundary.
    const double total = clock + static_cast<double>(service_ticks) / 50;
    const double time = total - static_cast<double>(service_days) * 86400;
    if (time >= 86400) {
      using namespace std::chrono;
      calendar(year_month_day{sys_days{state.date} + days{1}});
      ++service_days;
    }
    const double local = total - static_cast<double>(service_days) * 86400;
    vm.system["time"] = state.time =
        std::min(std::nextafter(86400.0f, 0.0f), static_cast<float>(local));
    if (sun_altitude) {
      const float elevation = sun_altitude(state.date, state.time);
      vm.system["sunalt"] =
          std::isfinite(elevation) ? std::clamp(elevation, -90.f, 90.f) : 0.f;
    }
    vm.system["gettime"] =
        static_cast<float>(static_cast<double>(script_ticks) / 50);
    if (host.schedule && host.next_stop < host.schedule->stops.size()) {
      const auto &stop = host.schedule->stops[host.next_stop];
      // The timetable is relative to the start of its service day.
      // A trip starting at 25:12 still has a local clock of 01:12.
      const auto first = host.schedule->stops.front().departure;
      const double now =
          service_day ? static_cast<double>(
                            (std::chrono::sys_days{state.date} - *service_day)
                                .count()) *
                                86400 +
                            local
                      : std::floor(first / 86400.0) * 86400 + total;
      host.delay_seconds = static_cast<float>(now - stop.departure);
    }
  }

  void tick(Controls input, bool startup = false) {
    textures.begin_frame();
    auto &v = vm.locals;
    v["throttle"] = state.throttle = axis(input.throttle);
    v["brake"] = state.brake = axis(input.brake);
    const float requested = axis(input.clutch);
    // The script supplies clutch torque as a function of pedal travel.
    // Limit pedal motion so a digital key can pass through the bite point.
    state.clutch = state.manual ? std::clamp(requested, state.clutch - dt,
                                             state.clutch + 7 * dt)
                                : requested;
    v["clutch"] = state.clutch;
    if (parking_release) {
      if (!state.parking_brake || state.gear == Gear::Neutral ||
          state.brake <= .1f || !state.traction_ready || --parking_release == 0)
        parking_release = 0;
      else if (state.transmission_gear != 0 ||
               v["antrieb_getr_forwardgearengaged"] != 0) {
        pulse("parking_brake_toggle");
        parking_release = 0;
      }
    }
    vm.system["timegap"] = dt;
    ignition();
    if (dispatcher_ticks > 0)
      dispatcher_frame();
    doors();
    const auto authored_frame = [&](float gap, int elapsed) {
      if (gap != dt)
        vm.system["timegap"] = gap;
      workshop.before_frame();
      climate.before_frame();
      vm.run(program, "frame", frame_budget);
      workshop.after_frame();
      if (gap != dt)
        vm.system["timegap"] = dt;
      // Clear the request lanes only after the authored script consumes
      // them. A skipped tick must retain pending passenger requests.
      for (std::size_t i = 0; passenger_requests; ++i, passenger_requests >>= 1)
        if (passenger_requests & 1u)
          vm.locals[request_key(i)] = 0;
      if (elapsed)
        climate.after_frame(elapsed);
      panel.after_frame();
      if (elapsed)
        equipment.after_frame(elapsed);
    };
    // Native input and physics advance at 50 Hz. At 60 Hz, an integer
    // phase accumulator executes exactly six authored frames per five
    // completed physics ticks, with distinct 1/60 s script timestamps.
    bool script_due = false;
    if (!startup && script_hz == 60) {
      const auto previous = script_phase;
      script_phase += 60;
      const auto frames = script_phase / 50;
      script_phase %= 50;
      const double start = static_cast<double>(script_ticks) / 50 -
                           static_cast<double>(previous) / (50 * 60);
      for (unsigned i = 0; i < frames; ++i) {
        vm.system["gettime"] =
            static_cast<float>(start + static_cast<double>(i) / 60);
        authored_frame(1.f / 60, i == 0 ? 1 : 0);
      }
      script_due = frames != 0;
    } else {
      // Keep the startup sequence and legacy 25/50 Hz replay semantics.
      const unsigned interval = startup ? 1 : 50 / script_hz;
      script_due = startup || ++pending_script_ticks >= interval;
      if (script_due) {
        const auto elapsed = startup ? 1u : pending_script_ticks;
        if (!startup)
          pending_script_ticks = 0;
        authored_frame(dt * static_cast<float>(elapsed),
                       static_cast<int>(elapsed));
      }
    }
    refresh(script_due);
    if (!startup) {
      const auto prior = state.contact;
      dynamics.update(dt, axis(input.steer, -1));
      if (state.contact && state.impact_speed > .3f &&
          (!prior || prior->id != state.contact->id)) {
        const auto pose = state.transform();
        const auto delta = state.contact->point - state.position;
        vm.system["coll_pos_x"] = dot(delta, pose.vector({1, 0, 0}));
        vm.system["coll_pos_y"] = dot(delta, pose.vector({0, 0, 1}));
        vm.system["coll_pos_z"] = dot(delta, pose.vector({0, 1, 0}));
        vm.system["coll_energy"] = state.impact_energy;
        if (trigger("collision"))
          refresh();
      }
      state.elapsed = static_cast<double>(++simulation_ticks) / 50;
      ++service_ticks;
    }
    ++script_ticks;
    clocks();
  }

  float local_index(std::size_t absolute) const {
    if (boundaries.empty())
      return static_cast<float>(absolute);
    if (absolute < service_origin || absolute > boundaries[leg_index])
      return -1;
    return static_cast<float>(absolute - service_origin);
  }

  // The dispatcher and physical route keep absolute indices. On-board
  // ticket printers and stop displays address one service at a time.
  bool service_callback(std::string_view name, Machine &machine) {
    if (!host.schedule || boundaries.empty() ||
        !name.starts_with("getttbusstop"))
      return false;
    const float count =
        static_cast<float>(boundaries[leg_index] - service_origin + 1);
    if (name == "getttbusstopcount")
      machine.push(count);
    else if (name == "getttbusstopindex")
      machine.push(local_index(host.next_stop));
    else if (name == "getttbusstopname" || name == "getttbusstopdep" ||
             name == "getttbusstoparr") {
      auto &index = machine.stack[0];
      const float rounded = std::nearbyint(index);
      index = index >= 0 && rounded < count
                  ? rounded + static_cast<float>(service_origin)
                  : -1;
      return host.handle(name, machine);
    } else
      return false;
    return true;
  }

  void announce(std::size_t next) {
    if (stop_triggers.empty() || !vm.event || !host.depot ||
        host.depot->globals.empty())
      return;
    const auto &v = vm.locals;
    const auto powered = [&](const char *id) {
      return v.contains(id) && v.at(id) > .3f;
    };
    if (!powered("elec_busbar_main") && !powered("elfa2_initialised"))
      return;
    if (powered("ibis_vor_stumm") ||
        (efad_printer && v.contains("efad_set_ansagen") &&
         (!powered("efad_set_ansagen") ||
          (v.contains("efad_modus") && v.at("efad_modus") == 7))))
      return;
    const auto &timetable = *host.schedule;
    const auto &name = timetable.stops[next].name;
    const auto &folder = host.depot->globals.front();
    if (folder.empty() || name.empty() ||
        std::ranges::find(host.depot->stops, name, &Stop::id) ==
            host.depot->stops.end())
      return;
    const bool terminal =
        boundaries.empty()
            ? next + 1 == timetable.stops.size() || name == timetable.target
            : next == boundaries[leg_index];
    // The mixer uses this hint only where both the script and the sound
    // graph declare a matching speaker. A readable scripted file wins.
    vm.notify("announcement", stop_triggers + (terminal ? " 1 " : " 0 ") +
                                  std::to_string(vm.system.at("gettime")) +
                                  " " + to_utf8(folder) + "\t" + to_utf8(name));
  }

  bool advance_stop(bool forward, bool silent = false) {
    if (!host.schedule)
      return pulse(silent    ? "ibis_vor_stumm"
                   : forward ? "ibis_vor"
                             : "ibis_rueck");
    const auto &stops = host.schedule->stops;
    const auto current = state.next_stop;
    if (forward ? current + 1 >= stops.size() : current == 0)
      return false;
    const auto next = forward ? current + 1 : current - 1;
    // Keep pass-through waypoints in the trip clock and stop cursor.
    // Avoid both the spoken button and the independent PA fallback.
    silent = silent || (forward && stops[next].stopping == 2);
    const bool changed = stops[next].name != stops[current].name;
    if (changed) {
      // GetTTBusstopIndex and GetTTDelay must already refer to the
      // destination. Scripts which advance the IBIS route themselves
      // still need the previous IBIS index until the button runs.
      host.next_stop = next;
      clocks();
      if (forward && !silent)
        announce(next);
      pulse(silent ? "ibis_vor_stumm" : forward ? "ibis_vor" : "ibis_rueck");
    }
    stop(next, silent || !changed || !forward);
    return true;
  }

  void stop(std::size_t index, bool silent = true) {
    if (!host.schedule || index >= host.schedule->stops.size())
      throw std::out_of_range("stop index outside the selected timetable");
    const auto &name = host.schedule->stops[index].name;
    host.next_stop = state.next_stop = index;
    state.stop = to_utf8(name);
    // A timetable can list two different stands with the same name.
    // The depot route and its IBIS index only contain one such stop.
    const float route = vm.locals["ibis_routeindex"];
    if (host.depot && route >= 0 &&
        route < static_cast<float>(host.depot->routes.size())) {
      const auto &list =
          host.depot->routes.at(static_cast<std::size_t>(route)).stops;
      // A circular route can call at a name twice. Match the active
      // leg in order, folding consecutive stands with the same name.
      auto cursor = list.begin(), match = list.end();
      const auto begin = std::min(index, service_origin);
      const auto &stops = host.schedule->stops;
      for (std::size_t i = begin; i <= index; ++i) {
        if (i > begin && stops[i].name == stops[i - 1].name)
          continue;
        match = std::find(cursor, list.end(), stops[i].name);
        if (match != list.end())
          cursor = match + 1;
      }
      if (match == list.end())
        match = std::find(list.begin(), list.end(), name);
      if (match != list.end()) {
        vm.locals["ibis_busstop"] = static_cast<float>(match - list.begin());
        run("macro:ibis_refreshbusstop");
        if (uses("macro:ibis_lcd-refresh", "ibis_cabindisplay"))
          run("macro:ibis_lcd-refresh");
        if (uses("macro:fahrscheindrucker-haltestelle", "haltestelle"))
          run("macro:fahrscheindrucker-haltestelle");
      }
    }
    vm.string_vars["act_busstop"] = name;
    // Align the automatic progress detector with a manual IBIS
    // advance. Otherwise the next frame repeats the same action
    // against the already advanced cursor and skips a stop.
    if (explicit_ibis_step && host.depot) {
      const auto &stops = host.depot->stops;
      const auto it = std::ranges::find(stops, name, &Stop::id);
      const float id =
          it == stops.end() ? -1 : static_cast<float>(it - stops.begin());
      vm.locals["index_przystanek"] = vm.locals["index_busstop_last"] = id;
      vm.locals["drzwi_pootwarciu"] = 1;
    }
    if (silent) {
      if (efad_printer)
        vm.locals["efad_stopno"] = local_index(index);
      if (atron_printer)
        vm.locals["atron_stop"] = vm.locals["atron_laststop"] =
            local_index(index);
      if (tt_stop_index)
        vm.locals["ibis_ttbusstop"] = local_index(index);
      if (last_stop_name)
        vm.string_vars["ibis_lastannouncementplayed"] = name;
    }
    clocks();
  }

  void clear_schedule() {
    // Tform_timetable.Button2Click retires the stop indices and
    // invalidates the selected timetable. Leave the independent HOF
    // sign and its manually usable IBIS controls as they were.
    boundaries.clear();
    leg_index = service_origin = 0;
    service_day.reset();
    host.schedule.reset();
    host.next_stop = state.next_stop = 0;
    host.delay_seconds = 0;
    state.stop.clear();
    vm.locals["schedule_active"] = 0;
    if (const auto it = vm.string_vars.find("act_busstop");
        it != vm.string_vars.end())
      it->second.clear();
    if (tt_stop_index)
      vm.locals["ibis_ttbusstop"] = -1;
  }

  void service(Text line, Text target, Text profile,
               std::optional<std::size_t> requested,
               std::optional<std::size_t> first) {
    if (!host.schedule)
      throw std::runtime_error(
          "a service change requires a selected timetable");
    auto &timetable = *host.schedule;
    if (!boundaries.empty()) {
      const auto next = std::upper_bound(boundaries.begin(), boundaries.end(),
                                         state.next_stop);
      const auto selected = requested.value_or(
          std::min(boundaries.size() - 1,
                   static_cast<std::size_t>(next - boundaries.begin())));
      if (selected >= boundaries.size() ||
          state.next_stop > boundaries[selected] ||
          (selected && state.next_stop < boundaries[selected - 1]))
        throw std::out_of_range("current stop outside selected service");
      const auto origin =
          first.value_or(selected ? boundaries[selected - 1] : 0);
      if (origin > state.next_stop ||
          (selected && origin < boundaries[selected - 1]) ||
          (!selected && origin != 0))
        throw std::out_of_range("invalid first stop for selected service");
      leg_index = selected;
      service_origin = origin;
    } else
      service_origin = state.next_stop;
    timetable.line = std::move(line);
    timetable.target = std::move(target);
    timetable.profile = std::move(profile);
    state.line = to_utf8(timetable.line);
    state.destination = to_utf8(timetable.target);
    vm.locals["schedule_active"] = 1;
    auto &vars = vm.locals;
    vars["ibis_busstop"] = 0;
    vars["ibis_busstop_index"] = -1;
    if (program.blocks.contains("trigger:ibis_eingabe")) {
      vars["ibis_mode"] = vars["ibis_input"] = vars["ibis_input_count"] = 0;
      vm.string_vars["ibis_cabindisplay"].clear();
      vm.string_vars["ibis_busstop_name"].clear();
      vm.string_vars["haltestelle"].clear();
    }
    bool assigned = false;
    if (host.depot) {
      const auto &terms = host.depot->termini;
      const auto it =
          std::ranges::find(terms, timetable.target, &Terminus::name);
      if (it != terms.end()) {
        assigned = sign(to_utf8(timetable.line), it->code);
        // The stock matrix's destination event also refreshes the physical
        // side and plug-in route boards. The manual IBIS macros alone leave
        // those displays stale. Preserve player electrical controls when
        // invoking the authored scheduled-sign trigger.
        if (assigned &&
            uses("trigger:ai_scheduled_settarget", "matrix_setsteckschild")) {
          const float master = vars["elec_busbar_main_sw"];
          const float battery = vars["elec_v_battery"];
          trigger("ai_scheduled_settarget");
          vars["elec_busbar_main_sw"] = master;
          vars["elec_v_battery"] = battery;
        }
      }
    }
    if (!assigned) {
      // An unmatched HOF entry must not retain the previous leg's
      // destination or route index on the IBIS.
      vars["ai_target_index"] = vars["target_index_int"] =
          vars["ibis_terminusindex"] = -1;
      vars["ibis_terminuscode"] = vars["ibis_route"] =
          vars["ibis_linie_suffix"] = 0;
      vars["ibis_routeindex"] = -1;
      if (efad_printer) {
        vars["efad_int_linie"] = vars["ziel_aktuell"] = vars["ziel_neu"] =
            vars["ziel_memory"] = -1;
        vm.string_vars["efad_linie"] = vm.string_vars["efad_linie_memory"] =
            timetable.line;
      }
      vars["ibis_liniekurs"] =
          static_cast<float>(std::max(0, numeric_line(state.line)));
      vars["ibis_linie_complex"] = 100 * vars["ibis_liniekurs"];
      vm.string_vars["setlineto"] = timetable.line;
      vm.string_vars["act_route"].clear();
    }
    if (state.next_stop < timetable.stops.size())
      stop(state.next_stop);
    else
      clocks();
  }

  bool sign(std::string_view line, int code, bool target_only = false) {
    if (!host.depot)
      return false;
    const auto &terms = host.depot->termini;
    const auto term =
        std::find_if(terms.begin(), terms.end(),
                     [code](const auto &t) { return t.code == code; });
    if (term == terms.end())
      return false;
    // The outside sign may be set before the driver enters a line
    // and route in the IBIS. Preserve the advertised service.
    const bool blank =
        target_only && !efad_printer &&
        uses("macro:ibis_setcomplexlinestring", "ibis_liniekurs") &&
        uses("trigger:ibis_eingabe", "ibis_routeindex");
    int number = blank ? 0 : numeric_line(line);
    // HOF routes normally encode the five-digit IBIS line (number and
    // two-digit suffix) followed by the two-digit route. Older content
    // also uses a plain line number followed by the route.
    if (!blank && number < 0 && !line.empty()) {
      int prefix = 0;
      const auto parsed =
          std::from_chars(line.data(), line.data() + line.size(), prefix);
      if (parsed.ec == std::errc{} && prefix <= 999)
        number = prefix;
    }
    const auto &routes = host.depot->routes;
    const bool icu400 = program.blocks.contains("macro:signcontroller_init") &&
                        program.blocks.contains("macro:powerblind_settarget");
    auto route = routes.end();
    int best = -1;
    if (!blank)
      for (auto it = routes.begin(); it != routes.end(); ++it) {
        if (it->terminus_code != code)
          continue;
        const int encoded = it->code / 100;
        const int match = !line.empty() && to_utf8(it->line) == line ? 4
                          : number >= 0 && encoded / 100 == number   ? 3
                          : encoded == number                        ? 2
                          : icu400                                   ? 1
                                                                     : -1;
        if (match > best) {
          best = match;
          route = it;
        }
      }
    const int encoded = route == routes.end() ? -1 : route->code / 100;
    int suffix = number > 0 && encoded / 100 == number ? encoded % 100 : 0;
    if (route == routes.end() && number > 0 && numeric_line(line) < 0) {
      // Some HOFs define only one direction of an alphanumeric route.
      // Retain the line suffix from another matching HOF direction.
      // An absent route index remains absent for the new destination.
      int inferred = -1;
      bool ambiguous = false;
      for (const auto &other : routes) {
        const int value = other.code / 100;
        if (value / 100 != number || value % 100 == 0)
          continue;
        const auto target =
            std::ranges::find(terms, other.terminus_code, &Terminus::code);
        if (target != terms.end() &&
            to_utf8(target->name).starts_with(std::string(line) + " ")) {
          suffix = value % 100;
          ambiguous = true;
          break;
        }
        if (inferred >= 0 && inferred != value % 100)
          ambiguous = true;
        inferred = value % 100;
      }
      if (!ambiguous && inferred >= 0)
        suffix = inferred;
    }
    auto &v = vm.locals;
    vm.string_vars["setlineto"] = from_utf8(line);
    state.line = std::string(line);
    state.destination = to_utf8(term->name);
    const auto index = static_cast<float>(term - terms.begin());
    v["ai_target_index"] = v["target_index_int"] = v["ibis_terminusindex"] =
        index;
    v["ibis_terminuscode"] = static_cast<float>(code);
    v["ibis_liniekurs"] = static_cast<float>(std::max(0, number));
    v["ibis_linie_complex"] =
        v["ibis_liniekurs"] * 100 + static_cast<float>(suffix);
    v["ibis_linie_suffix"] = static_cast<float>(suffix);
    v["ibis_route"] =
        route == routes.end() ? 0 : static_cast<float>(route->code % 100);
    v["ibis_routeindex"] =
        route == routes.end() ? -1 : static_cast<float>(route - routes.begin());
    // The EFAD printer uses its own selected line and target to
    // enable automatic progression. A mismatch resets its stop
    // counter every frame and retriggers the same announcement.
    if (efad_printer) {
      v["efad_int_linie"] = v["ibis_liniekurs"];
      v["ziel_aktuell"] = v["ziel_neu"] = v["ziel_memory"] = index;
      vm.string_vars["efad_linie"] = vm.string_vars["efad_linie_memory"] =
          vm.string_vars["linie_neu"] = from_utf8(line);
    }
    vm.string_vars["act_route"] = route == routes.end() ? Text{} : route->name;
    if (blank)
      vm.string_vars["ibis_busstop_name"].clear();
    run("macro:ibis_refreshterminustext");
    run("macro:ibis_setcomplexlinestring");
    if (icu400) {
      // ICU400 HOF route codes enumerate the available blind displays,
      // independently of the advertised route number.
      if (route != routes.end()) {
        v["_signcontroller_routeindex"] = static_cast<float>(route->code / 100);
        v["_signcontroller_destinationindex"] =
            static_cast<float>(route->code % 100);
      }
      v["_signcontroller_sentdatatosign"] = 1;
      v["powerblind_signcontroller_input"] = -1;
      trigger("ai_scheduled_settarget");
      if (v["_signcontroller_on"] == 13)
        run("macro:_signcontroller_processdisplaystring");
    }
    return true;
  }
};

Bus::Bus(const Config &c) : impl_(std::make_unique<Impl>(c)) {}
Bus::~Bus() = default;
Bus::Bus(Bus &&) noexcept = default;
Bus &Bus::operator=(Bus &&) noexcept = default;

Bus::Impl &Bus::edit() {
  // Once any mutable input, setup or external reference can change the
  // VM, the original construction options no longer describe this bus.
  impl_->launch.reset();
  return *impl_;
}

bool Bus::rolling_start(float speed, std::string *diagnostic) {
  const auto decline = [&](std::string reason) {
    if (diagnostic)
      *diagnostic = std::move(reason);
    return false;
  };
  if (!(speed > 0 && speed <= 13.4f))
    return decline(
        "Moving takeover needs a speed above zero and at most 13.4 m/s");
  if (impl_->state.manual)
    return decline("Moving takeover needs an automatic gearbox");
  if (!impl_->state.traction_ready)
    return decline("Moving takeover needs a powered vehicle");
  if (!impl_->launch)
    return decline("Moving takeover must precede inputs and script changes");
  if (!trailer() && impl_->state.surface_missing)
    return decline("No road support under the bus");
  if (trailer() && impl_->launch->approach.empty())
    return decline("An articulated bus needs a continuous approach behind it");
  // Work on an isolated candidate. A vehicle with an incompatible
  // selector, a stuck brake or an engine that stalls stays parked.
  auto candidate = std::make_unique<Impl>(*impl_->launch);
  auto &bus = *candidate;
  if (!bus.launch)
    return decline("The powertrain could not be initialized");
  auto failure = bus.dynamics.startup_approach(bus.launch->approach, speed);
  if (!failure.empty())
    return decline(std::move(failure));
  bus.launch.reset();
  const auto &s = bus.state;
  const Controls hold{.brake = 1};
  for (int n = 0; n < 15; ++n)
    bus.tick(hold, true);
  if (!bus.choose(Gear::Drive) || (s.parking_brake && !bus.parking()))
    return decline(
        "The selector or parking brake rejected the departure sequence");
  for (int n = 0; n < 100; ++n)
    bus.tick(hold, true);
  if (s.parking_brake || !s.traction_ready || s.gear != Gear::Drive)
    return decline("Drive did not engage with the parking brake released");
  // Feed the installed gearbox an acceleration profile at fixed steering.
  // Only the wheel and shaft inputs move. Startup ticks do not sweep
  // the map, advance the service clock, or add odometer distance.
  for (int n = 0; n < 45; ++n)
    bus.tick({}, true);
  const auto steps = static_cast<int>(std::ceil(speed / (1.6f * dt)));
  for (int n = 1; n <= steps; ++n) {
    bus.dynamics.startup_speed(speed * static_cast<float>(n) /
                               static_cast<float>(steps));
    bus.tick({.throttle = .48f}, true);
    if (!s.traction_ready || s.parking_brake)
      return decline("The powertrain disengaged while accelerating to the "
                     "scheduled speed");
  }
  bus.dynamics.startup_speed(speed);
  for (int n = 0; n < 60; ++n)
    bus.tick({}, true);
  bus.dynamics.startup_speed(speed);
  const auto &vars = bus.vm.locals;
  const auto value = [&](const std::string &name) {
    const auto it = vars.find(name);
    return it == vars.end() ? 0.f : it->second;
  };
  // Match Dynamics::update. Pneumatic formulas can be negative below
  // the shoe contact threshold, and also include aerodynamic drag.
  const auto force = [&](const std::string &name) {
    const float raw = value(name);
    return std::isfinite(raw) ? std::max(0.f, raw)
                              : std::numeric_limits<float>::infinity();
  };
  float brakes = force("brakeforce");
  for (std::size_t i = 0;
       i < bus.spec.axles.size() + bus.dynamics.trailers().size(); ++i) {
    const auto prefix = "axle_brakeforce_" + std::to_string(i);
    brakes += force(prefix + "_l") + force(prefix + "_r");
  }
  const bool electric = bus.elfa_drive && value("elfa2_powered") > .5f &&
                        value("elfa2_initialised") > .5f &&
                        value("elfa2_busbar_drive_v") > 500 &&
                        value("zfgearselector_requestedgear") > 0;
  if (!s.traction_ready || s.gear != Gear::Drive ||
      (s.transmission_gear <= 0 && !electric) ||
      !(s.rpm >= 0 && s.rpm < 3500) ||
      (s.engine_on && s.rpm <= 200 && !electric) ||
      !std::isfinite(value("m_wheel")))
    return decline("The engine or gearbox could not hold the scheduled speed");
  if (s.parking_brake || s.brake > 0 || s.throttle > 0 || s.door_front > .02f ||
      s.door_rear > .02f || !(brakes < 500.f + 6.f * speed * speed))
    return decline("A brake, door or pedal is still engaged");
  // A driven trailer can trace a smaller radius than the head pivot.
  const auto wheel_speed = value("velocity") / 3.6f;
  if (!(value("n_wheel") > 0 && std::isfinite(value("n_wheel"))) ||
      !(std::abs(value("velocity_ground") - speed * 3.6f) < .005f) ||
      !(bus.dynamics.trailer()
            ? wheel_speed > .4f * speed && wheel_speed < 1.5f * speed
            : std::abs(value("velocity") - speed * 3.6f) < .005f))
    return decline("The wheel and road speeds disagree at takeover");
  impl_ = std::move(candidate);
  if (diagnostic)
    diagnostic->clear();
  return true;
}

const Spec &Bus::spec() const { return impl_->spec; }
const State &Bus::state() const { return impl_->state; }
const Trailer *Bus::trailer() const { return impl_->dynamics.trailer(); }
std::span<const Trailer> Bus::trailers() const {
  return impl_->dynamics.trailers();
}
std::vector<WheelContact> Bus::wheel_contacts() const {
  return impl_->dynamics.wheel_contacts();
}
const Program &Bus::program() const { return impl_->program; }
Machine &Bus::machine() { return edit().vm; }
const Machine &Bus::machine() const { return impl_->vm; }
VehicleHost &Bus::host() { return edit().host; }
const VehicleHost &Bus::host() const { return impl_->host; }
const Image *Bus::script_texture(std::size_t index) const {
  return impl_->textures.image(index);
}
std::uint64_t Bus::texture_revision(std::size_t index) const {
  return impl_->textures.revision(index);
}

void Bus::step(float seconds, const Controls &c) {
  edit();
  if (!std::isfinite(seconds) || seconds < 0 || seconds > 3600)
    throw std::invalid_argument(
        "elapsed time must be between 0 and 3600 seconds");
  // Recover intervals that are exactly an integral tick count expressed
  // as a float. For example, 1.9f / .02 is just below 95. Preserve real
  // fractions and any earlier partial input through the conversion.
  const double interval = seconds / tick_seconds;
  const double whole = std::round(interval);
  const double requested =
      impl_->remainder +
      (static_cast<float>(whole * tick_seconds) == seconds ? whole : interval);
  const double rounded = std::round(requested);
  impl_->remainder =
      rounded > 0 && std::abs(rounded - requested) < 1e-6 ? rounded : requested;
  while (impl_->remainder + 1e-7 >= 1) {
    impl_->tick(c);
    impl_->remainder -= 1;
  }
}

bool Bus::set_gear(Gear gear) { return edit().choose(gear); }
Feedback Bus::feedback(float spring_scale, float effects_scale) const {
  return impl_->dynamics.feedback(spring_scale, effects_scale);
}
bool Bus::front_requires_parking() const { return impl_->front_parking; }
bool Bus::rear_requires_parking() const { return impl_->rear_parking; }
bool Bus::shift_requires_brake() const {
  if (state().manual || state().gear == Gear::Neutral)
    return false;
  const auto &values = impl_->vm.locals;
  // The ADL variant of door-3 releases its station brake on a pedal
  // sample after both leaves are within 0.01 of closed. The Scania
  // branch in the same macro instead waits for the accelerator.
  if (impl_->station_interlock && state().door_front < .1f) {
    const auto set = [&](const char *key) {
      const auto it = values.find(key);
      return it != values.end() && it->second != 0;
    };
    if (!set("is_scania") && set("stationbrake") && set("depressbrake"))
      return true;
  }
  // The DIWA relay evaluates Brake when its selector timer expires.
  // Moving the lever alone only updates gangvorwahl (requested gear).
  if (!impl_->pedal_interlock)
    return false;
  const auto current = values.find("antrieb_getr_gangwahl");
  return current != values.end() && current->second == 1;
}
bool Bus::shift(int gear) { return edit().shift(gear); }
bool Bus::has_rear_door() const { return impl_->has_rear_door(); }
std::size_t Bus::door_count() const { return impl_->door_count; }
bool Bus::request_entry(std::size_t lane) {
  return edit().request(lane, false);
}
bool Bus::request_exit(std::size_t lane) { return edit().request(lane, true); }
float Bus::door_opening(std::size_t n) const {
  return n && n <= door_count() ? impl_->openings[n - 1] : 0;
}

bool Bus::command(Action action) {
  edit();
  const bool result = impl_->command(action);
  impl_->refresh();
  return result;
}

Ignition Bus::ignition() const { return impl_->key_state(); }
Maintenance Bus::maintenance() const { return impl_->workshop.snapshot(); }
bool Bus::set_fuel_fraction(float fraction) {
  return edit().workshop.set_fraction(fraction);
}
bool Bus::maintain(MaintenanceAction action) {
  edit();
  if (!impl_->workshop.command(action))
    return false;
  impl_->refresh();
  return true;
}

bool Bus::trigger(std::string_view name) {
  edit();
  auto action = key(name);
  if (action.starts_with("trigger:"))
    action.erase(0, 8);
  if (action.starts_with("vehicle_") &&
      !impl_->program.blocks.contains("trigger:" + action)) {
    if (action.starts_with("vehicle_range_") &&
        (impl_->starter_timer >= 0 || impl_->shutdown_timer >= 0))
      return false;
    const auto control = std::string_view(action).substr(8);
    if (control == "refuel")
      return maintain(MaintenanceAction::Refuel);
    if (control == "refuel_stop")
      return maintain(MaintenanceAction::StopRefuel);
    if (control == "repair")
      return maintain(MaintenanceAction::Repair);
    if (control == "wash")
      return impl_->workshop.wash(true);
    if (control == "wash_stop")
      return impl_->workshop.wash(false);
    if (control.starts_with("fault_"))
      return impl_->workshop.fault(control.substr(6));
    const bool accepted = impl_->individual(control) ||
                          impl_->equipment.command(control) ||
                          impl_->climate.command(control);
    impl_->refresh();
    return accepted;
  }
  const bool logical = action.starts_with("terminal_");
  auto &panel = impl_->panel;
  if (logical) {
    action = panel.button(std::string_view(action).substr(9));
    if (action.empty())
      return false;
  }
  if ((action == "ibis_vor" || action == "ibis_vor_stumm" ||
       action == "ibis_rueck" ||
       (logical && (action == "efad_kup" || action == "efad_kdown"))) &&
      impl_->program.blocks.contains("trigger:" + action) &&
      panel.linked_controls()) {
    const bool result =
        impl_->advance_stop(action != "ibis_rueck" && action != "efad_kdown",
                            action == "ibis_vor_stumm");
    impl_->refresh();
    return result;
  }
  const int prior = panel.mode();
  bool result = impl_->trigger(action);
  if (result && action.starts_with("clever_click_"))
    impl_->dispatcher_ticks = 0;
  if (result)
    panel.pressed(action, prior, logical);
  if (!result) {
    if (action == "driver_hello" || action == "driver_thanks" ||
        action == "driver_pardon") {
      impl_->vm.notify("voice", "0 " + action.substr(7));
      result = true;
    }
  }
  impl_->refresh();
  return result;
}

Terminal Bus::terminal() const { return impl_->panel.snapshot(); }

Equipment Bus::equipment() const { return impl_->equipment.snapshot(); }
Climate Bus::climate() const { return impl_->climate.snapshot(); }

int Bus::indicator_direction() const {
  const auto &locals = impl_->vm.locals;
  const auto hazard = locals.find("lights_sw_warnblinker");
  const auto signal = locals.find("lights_sw_blinker");
  if ((hazard != locals.end() && hazard->second != 0) || signal == locals.end())
    return 0;
  return signal->second == 1 ? -1 : signal->second == 2 ? 1 : 0;
}

void Bus::passenger_lights(bool on) {
  auto &controller = edit();
  for (const auto *deck : {"unterdeck", "oberdeck"}) {
    const std::string base = std::string("cp_licht_") + deck;
    const auto name = base + "_toggle";
    const auto field = base + "_sw";
    if (!controller.uses(("trigger:" + name).c_str(), field))
      continue;
    const auto value = controller.vm.locals.find(field);
    if ((value != controller.vm.locals.end() && value->second != 0) != on)
      controller.pulse(name);
  }
  controller.refresh();
}

void Bus::passenger_windows(bool open) {
  auto &controller = edit();
  // The standard passenger-window controls toggle a same-named switch.
  // Inspect the authored trigger before using it and keep execution ordered.
  constexpr std::string_view prefix = "trigger:cp_klappfenster_";
  std::vector<std::string> windows;
  for (const auto &[name, block] : controller.program.blocks) {
    if (!name.starts_with(prefix))
      continue;
    const auto field = name.substr(8);
    if (std::ranges::any_of(block.instructions, [&](const Instruction &op) {
          return op.kind == Instruction::Kind::Store && op.name == field;
        }))
      windows.push_back(field);
  }
  std::ranges::sort(windows);
  for (const auto &field : windows) {
    const auto value = controller.vm.locals.find(field);
    if ((value != controller.vm.locals.end() && value->second != 0) != open)
      controller.pulse(field);
  }
  controller.refresh();
}

void Bus::set_event_sink(EventSink sink) { edit().vm.event = std::move(sink); }
void Bus::set_surface(SurfaceQuery surface) {
  edit().dynamics.set_surface(std::move(surface));
}
void Bus::set_collision_query(SweepQuery query) {
  edit().dynamics.set_collision_query(std::move(query));
}
void Bus::teleport(Point3 position, float heading) {
  edit().dynamics.place(position, heading);
}
void Bus::set_time(float seconds) {
  edit();
  impl_->clock = time_of_day(seconds);
  impl_->service_ticks = 0;
  impl_->service_days = 0;
  impl_->clocks();
}
void Bus::advance_clock(float seconds) {
  if (!(seconds > 0 && seconds <= 86400))
    throw std::invalid_argument("invalid clock advance");
  // Keep the unwrapped timetable clock across civil midnight.
  edit().clock += seconds;
  impl_->clocks();
}

void Bus::begin_trip(Schedule schedule, std::chrono::sys_days day) {
  if (schedule.stops.empty())
    throw std::invalid_argument("empty trip");
  auto &bus = edit();
  bus.boundaries.clear();
  bus.leg_index = bus.service_origin = 0;
  bus.service_day = day;
  bus.host.schedule = std::move(schedule);
  bus.host.next_stop = bus.state.next_stop = 0;
  const auto &trip = *bus.host.schedule;
  bus.service(trip.line, trip.target, trip.profile, {}, {});
}

void Bus::set_date(std::chrono::year_month_day date) {
  edit();
  impl_->calendar(date);
  impl_->clocks();
}
void Bus::set_weather(float temperature, float rain, int condition) {
  edit();
  impl_->climate.weather(temperature, rain, condition);
}
void Bus::set_humidity(float fraction) { edit().climate.humidity(fraction); }
void Bus::set_dewpoint(float temperature) { edit().climate.dew(temperature); }
void Bus::set_wind(float x, float z) { edit().climate.wind(x, z); }
void Bus::set_stop(std::size_t index) { edit().stop(index); }
void Bus::clear_schedule() {
  if (impl_->host.schedule || !impl_->boundaries.empty())
    edit().clear_schedule();
}
void Bus::set_service(const Text &line, const Text &target, const Text &profile,
                      std::optional<std::size_t> leg,
                      std::optional<std::size_t> first) {
  edit();
  impl_->service(line, target, profile, leg, first);
}
bool Bus::uses_passenger_balance() const {
  return impl_->dynamics.uses_passenger_balance();
}
void Bus::set_passengers(unsigned count,
                         std::span<const PassengerLoad> sections) {
  edit().dynamics.set_passengers(count, sections);
}
bool Bus::set_sign(std::string_view line, int code, bool target_only) {
  return edit().sign(line, code, target_only);
}

} // namespace openbus::vehicle
