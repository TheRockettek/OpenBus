#include "graph.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace openbus::audio::detail {

namespace {
using View = std::string_view;
namespace fs = std::filesystem;

struct Reader {
  std::string data;
  View rest;
  std::size_t line = 0;

  explicit Reader(const fs::path &file) : data(read_text(file)), rest(data) {}

  View next() {
    if (rest.empty())
      throw std::runtime_error("missing sound parameter");
    ++line;
    const auto end = rest.find_first_of("\r\n");
    auto result = rest.substr(0, end);
    if (end == View::npos)
      rest = {};
    else
      rest.remove_prefix(end + (rest.substr(end).starts_with("\r\n") ? 2 : 1));
    return result.substr(0, result.find_last_not_of(" \t") + 1);
  }

  std::string name() {
    const auto line_text = next();
    const auto begin = line_text.find_first_not_of(" \t");
    return begin == View::npos ? std::string{}
                               : std::string(line_text.substr(begin));
  }

  float value() {
    auto token = name();
    const auto end = token.find_first_of(" \t'");
    if (end != View::npos)
      token.resize(end);
    std::replace(token.begin(), token.end(), ',', '.');
    return numeric(token);
  }

  int integer(int max) {
    const float number = value();
    if (number < 0 || number > static_cast<float>(max) ||
        std::trunc(number) != number)
      throw std::runtime_error("integer outside sound parameter range");
    return static_cast<int>(number);
  }

  Point3 point() {
    const float x = value(), z = value(), y = value();
    return {x, y, z};
  }
};

fs::path configuration(const Content &content, const fs::path &bus, bool ai,
                       bool coach_alias) {
  Reader in(bus);
  while (!in.rest.empty()) {
    if (key(in.next()) != (ai ? "[sound_ai]" : "[sound]"))
      continue;
    const auto name = in.name();
    const auto folder = bus.parent_path();
    // The six BR146_X10 coaches share their definitions, RE160
    // controller and sound graph with RE160_X10. Only the local
    // graph's filename differs. The declared name always wins.
    if (coach_alias && !ai && key(folder.filename().string()) == "br146_x10" &&
        key(name) == "sound\\sound.cfg" && content.find(folder, name).empty()) {
      const auto file = key(bus.filename().string());
      for (const auto *base : {"dabpza785", "dbpbzfa766", "dbpza780"}) {
        if (file != std::string(base) + ".ovh" &&
            file != std::string(base) + "_high.ovh")
          continue;
        if (key(in.data).find("script\\re160.osc") != std::string::npos)
          return content.require(folder, "Sound/sound_wagen.cfg");
      }
    }
    return content.require(folder, name);
  }
  throw std::runtime_error(bus.string() + ": missing [sound] configuration");
}
} // namespace

// Ordinals from mc_hilfsfunktionen.TBoolClass.Funktion at 007f02b4.
bool Condition::accepts(float value) const {
  switch (comparison) {
  case 0:
    return value != reference;
  case 1:
    return value == reference;
  case 2:
    return value < reference;
  case 3:
    return value > reference;
  case 4:
    return value <= reference;
  case 5:
    return value >= reference;
  default:
    return false;
  }
}

fs::path Graph::source(const Content &content, const fs::path &vehicle, bool ai,
                       bool coach_alias) {
  return configuration(content, content.require(vehicle), ai, coach_alias);
}

Graph Graph::load(const Content &content, const fs::path &vehicle, bool ai) {
  return read(content, source(content, vehicle, ai));
}

Graph Graph::read(const Content &content, const fs::path &config) {
  const auto path = content.require(config);
  Graph graph;
  graph.folder = path.parent_path();
  Reader in(path);
  std::optional<Range> choice;
  Node *current = nullptr;
  try {
    while (!in.rest.empty()) {
      const auto item = in.next();
      if (!item.starts_with('['))
        continue;
      const auto tag = key(item);
      if (tag == "[next_random]") {
        choice = Range{static_cast<float>(in.integer(1000000)), in.value(),
                       in.value()};
      } else if (tag == "[sound]" || tag == "[loopsound]") {
        if (graph.nodes.size() >= 4096)
          throw std::runtime_error("sound node limit exceeded");
        current = &graph.nodes.emplace_back();
        current->choice = choice;
        choice.reset();
        // An empty immediate filename is a dynamic SoundFile slot.
        current->file = in.name();
        if (tag == "[loopsound]") {
          current->sample_rate = in.value();
          current->pitch = key(in.name());
          current->reference = in.value();
          if (current->pitch.empty() || current->sample_rate <= 0 ||
              current->reference <= 0)
            throw std::runtime_error(
                "invalid loopsound rate, variable or reference");
        }
        current->gain = in.value();
      } else if (!current)
        continue;
      else if (tag == "[3d]") {
        current->position = in.point();
        current->radius = std::max(0.0f, in.value());
      } else if (tag == "[dir]")
        current->direction = normalized(in.point());
      else if (tag == "[viewpoint]")
        current->viewpoint = static_cast<unsigned>(in.integer(255));
      else if (tag == "[noloop]")
        current->loop = false;
      else if (tag == "[onlyone]")
        current->exclusive = true;
      else if (tag == "[trigger]")
        current->triggers.push_back(key(in.name()));
      else if (tag == "[volcurve]")
        current->gains.emplace_back(key(in.name()), Curve{});
      else if (tag == "[pnt]" && !current->gains.empty()) {
        const auto x = in.value(), y = in.value();
        current->gains.back().second.emplace_back(x, y);
      } else if (tag == "[conditionsingle]" || tag == "[conditionint]") {
        current->conditions.push_back(
            {key(in.name()), in.value(), in.integer(5)});
      } else if (tag == "[conditionbool]") {
        const auto variable = key(in.name());
        current->conditions.push_back({variable, 0, in.integer(1) ? 0 : 1});
      }
    }
  } catch (const std::exception &e) {
    throw std::runtime_error(path.string() + ":" + std::to_string(in.line) +
                             ": " + e.what());
  }
  for (auto &node : graph.nodes) {
    for (auto &[name, curve] : node.gains) {
      std::stable_sort(
          curve.begin(), curve.end(),
          [](const auto &a, const auto &b) { return a.first < b.first; });
    }
  }
  if (graph.nodes.empty())
    throw std::runtime_error(path.string() + ": empty sound graph");
  return graph;
}

} // namespace openbus::audio::detail
