#include "ambient.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>

namespace openbus::audio::detail {
namespace {
namespace fs = std::filesystem;
float value(const Numbers &vars, const char *name) {
  const auto it = vars.find(name);
  return it != vars.end() && std::isfinite(it->second) ? it->second : 0;
}

// Ignore whitespace, comments and case when comparing two local object
// declarations. The original files always go through the regular readers.
using Rows = std::vector<std::string>;
Rows description(const fs::path &file) {
  std::istringstream source(read_text(file));
  Rows result;
  for (std::string line; std::getline(source, line);) {
    line.erase(line.find_last_not_of(" \t\r") + 1);
    const auto first = line.find_first_not_of(" \t");
    if (first == line.npos || line[first] == '\'')
      continue;
    result.push_back(key(line.substr(first)));
  }
  return result;
}

bool declares(const Rows &rows, std::string_view target) {
  const auto sound = std::ranges::find(rows, std::string_view{"[sound]"});
  return sound != rows.end() && sound + 1 != rows.end() && sound[1] == target &&
         std::ranges::count(rows, std::string_view{"[sound]"}) == 1;
}
} // namespace

Replacement alternate_scenery(const Content &content, const fs::path &root,
                              const fs::path &object) {
  const auto relative = key(object.lexically_relative(root).generic_string());
  constexpr auto rain =
      "numazu_project/numazu_background_sounds/newrainy_cube.sco";
  constexpr auto crossing =
      "numazu_project/vendor/kamy's_objects/sidewalk signal numazu led 01.sco";
  constexpr auto stairs = "x10 objekte/u-bahn/fehrbelliner/ubahn_rsp_05.sco";
  const char *other = nullptr;
  if (relative == rain)
    other = "Numazu_Project/Numazu_Background_Sounds/NewRainy_cube1.sco";
  if (relative == crossing)
    other = "Numazu_Project/TrafficLight/Sidewalk Signal Numazu LED 01.sco";
  if (relative == stairs)
    other = "Buildings_MC/Ubahn_Rsp_05.sco";
  if (!other)
    return {};
  const auto alternate = content.find(root, other);
  if (alternate.empty() ||
      key(alternate.lexically_relative(root).generic_string()) != key(other))
    return {};
  auto a = description(object);
  const auto b = description(alternate);
  if (relative == rain) {
    // A second cube fixes two names, including a .cfg listed as a script.
    const auto script = std::ranges::find(a, std::string_view{"[script]"});
    if (!declares(a, "sound\\newrainy_sound.cfg") || a.end() - script < 3 ||
        script[1] != "1" || script[2] != "new_rainy_sound.cfg" ||
        !content.find(object.parent_path(), script[2]).empty())
      return {};
    std::ranges::find(a, std::string_view{"[sound]"})[1] =
        "sound\\new_rainy_sound.cfg";
    script[2] = "script\\newrainy.osc";
    if (a == b)
      return {alternate, alternate};
  } else if (relative == crossing) {
    // The separate Numazu root version has different crossing phases.
    // Match the complete TrafficLight declaration only.
    if (declares(a, "sound\\pedestrian_numazu_sound.cfg") && a == b &&
        std::ranges::find(a, std::string_view{"script\\ampel_sidewalk.osc"}) !=
            a.end()) {
      const bool local =
          !content.find(object.parent_path(), "script/ampel_sidewalk.osc")
               .empty();
      return {alternate, local ? object : alternate};
    }
  } else {
    // Fehrbelliner changes the groups, display name and detail factor.
    // The escalator script, mesh and material block must still match.
    const auto begin = std::ranges::find(a, std::string_view{"[varnamelist]"});
    const auto end = std::ranges::find(a, std::string_view{"[fixed]"});
    const auto base = std::ranges::find(b, std::string_view{"[varnamelist]"});
    const auto last = std::ranges::find(b, std::string_view{"[fixed]"});
    if (!declares(a, "sound\\rolltreppe_sound.cfg") || begin >= end ||
        end == a.end() || base >= last || last == b.end() ||
        !std::equal(begin, end, base, last))
      return {};
    constexpr auto script = "Script/rolltreppe.osc";
    if (read_text(content.require(object.parent_path(), script)) ==
        read_text(content.require(alternate.parent_path(), script)))
      return {alternate, object};
  }
  return {};
}

bool excluded_sound(std::string_view name) {
  const auto lower = key(name);
  for (const auto *token :
       {"music", "musik", "song", "melod", "glocksp", "orgel", "organplay",
        "church_organ", "chime", "jukebox", "radio", "karaoke", "claw_machine"})
    if (lower.find(token) != lower.npos)
      return true;
  return false;
}

bool AmbientState::matches(const Emitter &object) const {
  return active && object.id == id && object.profile == profile;
}

bool AmbientState::continuous(const Machine &host, double now) const {
  const auto delta = now - last_time;
  const auto civil = value(host.system, "time") - last_clock;
  return active && delta >= 0 && delta <= .25 &&
         std::abs(std::remainder(civil - delta, 86400.)) < .3;
}

void AmbientState::assign(const Emitter &object) {
  vm = Machine{};
  id = object.id;
  profile = object.profile;
  vm.seed = static_cast<std::uint32_t>(id ^ (id >> 32)) + 1;
  active = failed = false;
}

bool AmbientState::run(
    const Emitter &object, const Program *program, const Machine &host,
    double now, unsigned interval, std::uint64_t &calls,
    std::function<void(std::string_view, std::string_view)> receiver) {
  const bool first = !active;
  if (first)
    script_time = now - .02;
  active = true;
  last_time = now;
  last_clock = value(host.system, "time");
  auto &vars = vm.locals;
  // A crossing can switch while distant. Sample its transition at the
  // original rate before returning to the distance-based cadence.
  if (!first && last_signal != object.signal)
    interval = 1;
  last_signal = object.signal;
  // The desktop's traffic lights already use the source phase
  // ordinal. An unbound placement has no active crossing aspect.
  vars["trafficlightphase"] = static_cast<float>(object.signal);
  vars["inuse"] = object.in_use ? 1.f : 0.f;
  const float night = object.night >= 0 ? std::min(1.f, object.night)
                      : host.system.contains("nightlighta")
                          ? value(host.system, "nightlighta")
                      : value(host.system, "sunalt") < -3 ? 1.f
                                                          : 0.f;
  for (const auto *name :
       {"nightlighta", "nightlightb", "nightlightc", "nightlight"})
    vars[name] = night;
  vars["preciptype"] = value(host.locals, "preciptype");
  vars["streetcond"] = value(host.locals, "streetcond");
  if (!program || failed)
    return false;
  try {
    const double period = .02 * interval;
    double step = first ? .02 : period;
    if (!first && script_time + step - .00001 > now)
      return true;
    vm.system = host.system;
    vm.system["timegap"] = .02f;
    vm.event = std::move(receiver);
    if (first && program->blocks.contains("init"))
      vm.run(*program, "init", 50000);
    if (program->blocks.contains("frame")) {
      for (int i = 0; i < 13 && script_time + step - .00001 <= now; ++i) {
        script_time += step;
        vm.system["timegap"] = static_cast<float>(step);
        vm.system["gettime"] = static_cast<float>(script_time);
        const auto local_seconds = last_clock - (now - script_time);
        vm.system["time"] = static_cast<float>(
            local_seconds < 0 ? local_seconds + 86400 : local_seconds);
        ++calls;
        vm.run(*program, "frame", 20000);
        step = period;
      }
    }
    vm.event = {};
    if (vm.unhandled.empty())
      return true;
  } catch (const std::runtime_error &) {
    // Keep the rest of the soundscape audible after a bad controller.
  }
  vm.event = {};
  failed = true;
  return false;
}

} // namespace openbus::audio::detail
