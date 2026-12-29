#include "frame.hpp"

#include <stdexcept>

namespace openbus::render {
LayerMask parse_layers(std::string_view list) {
  LayerMask result;
  while (true) {
    const auto end = list.find(',');
    const auto name = list.substr(0, end);
    auto found =
        std::find_if(layers.begin(), layers.end(),
                     [&](const auto &layer) { return layer.key == name; });
    if (found == layers.end())
      throw std::invalid_argument("unknown scene layer '" + std::string(name) +
                                  "', see --list-layers");
    result.set(static_cast<std::size_t>(found - layers.begin()));
    if (end == list.npos)
      return result;
    list.remove_prefix(end + 1);
  }
}

std::string layer_names(LayerMask mask) {
  std::string names;
  for (std::size_t i = 0; i < layers.size(); ++i)
    if (mask[i]) {
      if (!names.empty())
        names += ',';
      names += layers[i].key;
    }
  return names;
}

LayerCounts count_layers(const Frame &f) {
  LayerCounts result{};
  const auto &e = f.environment;
  for (const auto &draw : f.draws) {
    ++result.at(index(draw.source.layer));
    result[index(Layer::GroundLights)] += bool(draw.ground_light);
    if (draw.mesh)
      for (const auto &p : draw.mesh->parts)
        result[index(Layer::Textures)] +=
            !draw.material(p.material).texture.empty();
  }
  result[index(Layer::Mirrors)] = f.mirrors.size();
  result[index(Layer::Shadows)] = e.shadows;
  result[index(Layer::Contacts)] = f.contacts.size();
  result[index(Layer::Lights)] = f.lights.size();
  result[index(Layer::Flares)] = f.flares.size();
  result[index(Layer::Headlights)] = e.headlights > 0;
  result[index(Layer::Particles)] = f.particles.size();
  result[index(Layer::Precipitation)] = e.rain > .001f;
  result[index(Layer::Sky)] = e.sky_enabled;
  result[index(Layer::Fog)] = e.fog_density > 0;
  return result;
}

void filter(Frame &f, LayerMask mask) {
  if (mask.none())
    return;
  f.static_prefix.reset();
  auto hidden = [&](Layer layer) { return mask.test(index(layer)); };
  auto removed = [&](const auto &item) {
    const auto &s = item.source;
    return hidden(s.layer) || (s.parent != Layer::Other && hidden(s.parent));
  };
  std::erase_if(f.draws, removed);
  std::erase_if(f.contacts, removed);
  std::erase_if(f.lights, removed);
  std::erase_if(f.flares, removed);
  auto &e = f.environment;
  if (hidden(Layer::Particles))
    f.particles.clear();
  if (hidden(Layer::Contacts))
    f.contacts.clear();
  if (hidden(Layer::Lights))
    f.lights.clear();
  if (hidden(Layer::Flares))
    f.flares.clear();
  if (hidden(Layer::Headlights) || hidden(Layer::Player))
    e.headlights = 0;
  if (hidden(Layer::Sky))
    e.sky_enabled = false;
  if (hidden(Layer::Fog))
    e.fog_density = 0;
  if (hidden(Layer::Shadows))
    e.shadows = false;
  if (hidden(Layer::Precipitation)) {
    e.ground_wetness = std::max(e.rain, e.ground_wetness);
    e.rain = 0;
  }
  const bool textures = hidden(Layer::Textures);
  if (textures)
    e.precipitation_texture.clear();
  const bool mirrors =
      hidden(Layer::Mirrors) || hidden(Layer::Player) || textures;
  for (auto &d : f.draws) {
    if (hidden(Layer::GroundLights))
      d.ground_light.reset();
    if (!d.mesh)
      continue;
    if (textures) {
      d.edit_materials();
      if (d.overrides.empty())
        d.overrides = d.mesh->materials;
      for (auto &m : d.overrides)
        m.texture.clear();
      for (auto &b : d.bindings) {
        b.light_map.clear();
        b.night_map.clear();
        b.bump_map.clear();
        b.extra_light_maps.clear();
        b.detail_map.clear();
        b.coverage_mask.clear();
        b.transparency.clear();
        b.environment.clear();
        b.environment_mask.clear();
        b.bump = b.reflection = b.light = 0;
      }
    } else if (mirrors && !f.mirrors.empty()) {
      for (std::size_t i = 0; i < d.mesh->materials.size(); ++i) {
        const auto &path = d.material(i).texture;
        if (!path.empty() &&
            std::any_of(f.mirrors.begin(), f.mirrors.end(),
                        [&](const auto &m) { return path == m.texture; })) {
          d.edit_materials();
          if (d.overrides.empty())
            d.overrides = d.mesh->materials;
          d.overrides[i].texture.clear();
        }
      }
    }
  }
  if (mirrors)
    f.mirrors.clear();
}

LayerScope::LayerScope(Frame &f, Layer layer, std::uint64_t id, Layer parent)
    : frame(f), source{layer, id, parent}, draws(f.draws.size()),
      contacts(f.contacts.size()), lights(f.lights.size()),
      flares(f.flares.size()) {}

LayerScope::~LayerScope() {
  auto assign = [&](auto &items, std::size_t start) {
    for (auto i = start; i < items.size(); ++i)
      if (items[i].source.layer == Layer::Other)
        items[i].source = source;
  };
  assign(frame.draws, draws);
  assign(frame.contacts, contacts);
  assign(frame.lights, lights);
  assign(frame.flares, flares);
}
} // namespace openbus::render
