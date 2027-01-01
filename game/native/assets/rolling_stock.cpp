#include "rolling_stock.hpp"
#include "depot.hpp"
#include "detail.hpp"

#include <sstream>

namespace openbus::assets {
using detail::trim;
namespace {
std::string station(std::string_view value) {
  auto result = key(trim(value));
  for (const auto *prefix : {"s+u ", "s ", "u ", "bhf. ", "bhf "})
    if (result.starts_with(prefix))
      result = trim(
          std::string_view(result).substr(std::string_view(prefix).size()));
  if (result.ends_with(" bhf."))
    result.resize(result.size() - 5);
  if (result.ends_with(" bhf"))
    result.resize(result.size() - 4);
  return result;
}

float wheel_rotation(const RailSpec &spec, const RailState &s) {
  return s.metres * (s.reversed ? -1.f : 1.f) /
         std::max(.25f, spec.wheel_diameter * .5f);
}

bool diesel(const std::string &family) {
  return family == "br218" || family == "br132" || family == "ohe";
}

Numbers controls(const RailSpec &spec, const RailState &s,
                 const std::string &family) {
  // The frame transform already includes reversal. Select the local end
  // on which the head or tail lamp is physically mounted.
  const bool wf = s.headlights && !s.reversed, wr = s.headlights && s.reversed;
  const bool rf = s.taillights && s.reversed, rr = s.taillights && !s.reversed;
  Numbers vars{{"lights_white", float(wf)},
               {"lights_red", float(rf)},
               {"lights_white_front", float(wf)},
               {"lights_white_rear", float(wr)},
               {"lights_red_front", float(rf)},
               {"lights_red_rear", float(rr)},
               {"ai_light", float(s.night)},
               {"lights_side", float(s.headlights)},
               {"ccr_ison", 1},
               {"ai_brakelights", float(s.braking)},
               {"ai_engine", float(s.headlights)},
               {"ai_lights", float(s.night)},
               {"velocity", s.speed * 3.6f},
               {"nightlighta", float(s.night)},
               {"train_frontcoupling", float(!wf && !rf)},
               {"train_backcoupling", float(!wr && !rr)},
               {"rollband_pos_neu", -1}};
  const bool left = (s.platform < 0) != s.reversed;
  for (int i = 1; i <= 4; ++i) {
    const auto start = "door_" + std::to_string(i);
    const auto name = start + (left ? "l" : "r");
    vars[name] = vars[name + "_e"] = std::clamp(s.doors, 0.f, 1.f);
  }
  const float wheel = wheel_rotation(spec, s);
  for (std::size_t i = 0; i < spec.axles.size(); ++i) {
    const auto name = "wheel_rotation_" + std::to_string(i);
    vars[name + "_l"] = vars[name + "_r"] = wheel;
  }
  if (diesel(family)) {
    // Simplified traction request for visual-only timetable vehicles.
    // The speed range is used when a script-provided RPM is absent.
    const float throttle =
        s.braking ? 0.f : std::clamp(std::abs(s.speed) * .09f, 0.f, 1.f);
    const float rpm = .32f + .68f * throttle;
    const float streams = family == "br218" ? 2.f : 1.f;
    vars["fx_freq"] = rpm * 10 * streams;
    vars["fx_vel"] = (3 + rpm * .8f * throttle) * streams;
    vars["fx_alpha"] = .05f + throttle / 3;
    vars["fx_leben"] = (.5f + throttle) * 5 / 1.5f;
  }
  return vars;
}
} // namespace

RailVisual::RailVisual(const Content &content, Library &library,
                       const std::filesystem::path &vehicle, bool standins) {
  auto parsed = rail_spec(content, vehicle);
  const bool attachment = !parsed;
  if (attachment) {
    // A separately positioned bogie can point back across its own
    // coach. Its signed coupling distances describe the attachment
    // chain and cannot be used to create a substitute coach body.
    auto component = rail_component(content, vehicle);
    if (component && component->visual)
      parsed = std::move(component->spec);
  }
  if (!parsed)
    throw std::runtime_error("no usable rail vehicle dimensions in " +
                             vehicle.string());
  spec_ = std::move(*parsed);
  model_ = library.model(vehicle);
  const auto &source = model_->info().source;
  const auto home = source.parent_path();
  family_ = key(home.filename().string());
  if (!attachment && standins && model_->instances({}, 1, View::AI).empty() &&
      model_->failed_mesh_count())
    substitute_ = detail::rolling_standin(*model_, spec_);
  if (!spec_.numbers.empty()) {
    try {
      std::istringstream in(read_text(spec_.numbers));
      std::string row;
      while (numbers_.size() < 65536 && std::getline(in, row)) {
        const auto value = trim(row);
        if (!value.empty() && value.size() < 96 && !value.starts_with('\'') &&
            !value.starts_with('['))
          numbers_.push_back(from_utf8(value));
      }
    } catch (const std::runtime_error &) {
    }
  }
  if (family_ != "a3" && family_ != "br275")
    return;
  const auto file = content.find(home, "Berlin.hof");
  if (file.empty())
    return;
  try {
    const auto depot = Depot::load(file);
    for (const auto &target : depot.termini) {
      const auto index = station(to_utf8(target.name));
      if (index.empty())
        continue;
      Target t;
      if (!target.fields.empty())
        t.label = target.fields[0];
      const auto picture = [&](std::size_t i) -> Text {
        if (family_ != "a3" || target.fields.size() <= i ||
            target.fields[i].empty())
          return {};
        const auto name = to_utf8(target.fields[i]);
        // HOF entries are plain basenames in the shared A3 display
        // directory. Reject paths rather than guessing another root.
        if (name.find_first_of("/\\:") != name.npos || name == "." ||
            name == "..")
          return {};
        const auto rel = "../../Anzeigen/A3/" + name;
        return library.texture(source, rel).empty() ? Text{} : from_utf8(rel);
      };
      t.flap = picture(1);
      t.roller = picture(2);
      destinations_.try_emplace(index, std::move(t));
    }
  } catch (const std::runtime_error &) {
    // A missing destination table does not discard usable geometry.
    destinations_.clear();
  }
}

const Numbers &RailVisual::channels(RailChannels &cache,
                                    const RailState &state) const {
  const RailChannels::Switches switches{
      state.doors,      state.platform, state.reversed, state.headlights,
      state.taillights, state.braking,  state.night};
  // Diesel traction also changes the emitter frequencies and opacity.
  if (cache.owner.lock() != model_ || cache.switches != switches ||
      diesel(family_)) {
    cache.values = controls(spec_, state, family_);
    cache.switches = switches;
    cache.wheels.clear();
    for (const auto &[name, value] : cache.values)
      if (name.starts_with("wheel_rotation_"))
        cache.wheels.push_back(name);
    cache.owner = model_;
  } else {
    cache.values.at("velocity") = state.speed * 3.6f;
    const auto rotation = wheel_rotation(spec_, state);
    for (const auto &name : cache.wheels)
      cache.values.at(name) = rotation;
  }
  return cache.values;
}

RailFrame RailVisual::sample(const RailState &state, float screen_ratio) const {
  if (!std::isfinite(state.speed) || !std::isfinite(state.metres) ||
      !std::isfinite(state.doors) || !std::isfinite(screen_ratio) ||
      screen_ratio < 0)
    throw std::invalid_argument("invalid rail visual state");
  RailFrame out;
  auto &vars = out.variables;
  vars = controls(spec_, state, family_);
  out.parts = model_->instances(vars, screen_ratio, View::AI);
  if (out.parts.empty() && screen_ratio < 1)
    out.parts = model_->instances(vars, 1, View::AI);
  if (out.parts.empty() && substitute_) {
    auto &replacement = out.parts.emplace_back();
    replacement.mesh = substitute_;
    out.substitute = true;
    replacement.materials = substitute_->materials;
    for (auto &material : replacement.materials) {
      if (material.name == "passenger_glass" && state.night)
        material.emissive = {.52f, .41f, .25f};
      else if (material.name.starts_with("lights_")) {
        const auto input = vars.find(material.name);
        if (input == vars.end() || input->second < .5f)
          continue;
        material.emissive = material.name.starts_with("lights_white")
                                ? Point3{2.3f, 2.1f, 1.6f}
                                : Point3{1.65f, .014f, .008f};
      }
    }
  }
  if (!out.parts.empty() && !out.substitute)
    out.signs = signs(state);
  return out;
}

std::unordered_map<std::string, Text>
RailVisual::signs(const RailState &state) const {
  std::unordered_map<std::string, Text> signs;
  if (model_->info().text_textures.empty())
    return signs;
  if (!numbers_.empty())
    signs["number"] = numbers_[state.number_index % numbers_.size()];
  signs["terminus"] = from_utf8(state.destination);
  auto match = destinations_.find(station(state.destination));
  if (match != destinations_.end()) {
    const auto &t = match->second;
    if (!t.label.empty())
      signs["terminus"] = t.label;
    if (!t.flap.empty())
      signs["fallblatt_aktu"] = signs["fallblatt_neu"] = t.flap;
    if (!t.roller.empty())
      signs["rollband_aktu"] = signs["rollband_neu"] = t.roller;
  }
  return signs;
}
} // namespace openbus::assets
