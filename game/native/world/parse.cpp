#include "chrono.hpp"
#include "data_reader.hpp"
#include "detail.hpp"

#include <algorithm>
#include <bit>
#include <fstream>
#include <stdexcept>

namespace openbus::world::detail {
namespace {

using data::Reader;

Point3 xyz(Reader &r) { return {r.number(), r.number(), r.number()}; }
Point3 xzy(Reader &r) {
  auto p = xyz(r);
  return {p.x, p.z, p.y};
}

Spline read_segment(Reader &r, int version, bool with_height) {
  r.integer<int>(); // reserved priority field
  Spline s;
  s.file = platform::path(r.text());
  s.id = r.integer();
  s.previous = r.integer();
  s.next = r.integer();
  s.start = xyz(r);
  s.heading = r.number();
  s.length = r.number();
  s.radius = r.number();
  if (!(std::abs(s.length) <= 100000))
    r.fail("invalid spline length");
  s.grade_start = r.number() / 100;
  s.grade_end = r.number() / 100;
  if (with_height)
    s.delta_height = r.number();
  s.cant_start = r.number() / 100;
  s.cant_end = r.number() / 100;
  if (version >= 14) {
    s.skew_start = r.number();
    s.skew_end = r.number();
  }
  s.start_z = r.number();
  s.mirror = key(r.text()) == "mirror";
  return s;
}

Placement read_placement(Reader &r, const std::string &tag, int version) {
  Placement p;
  auto &obj = p.object;
  obj.complexity = r.integer<int>();
  if (tag == "[splineattachement_repeater]") {
    r.integer<int>(); // the source tile has the original attachment
    p.offset = r.integer<int>();
    if (p.offset < 0)
      r.fail("negative repeat offset");
  }
  obj.file = platform::path(r.text());
  obj.id = r.integer();
  if (tag == "[object]") {
    p.position = xzy(r);
  } else if (tag == "[attachobj]") {
    p.type = Placement::Type::child;
    obj.parent_id = r.integer();
    if (r.integer<int>() != 0)
      r.fail("unsupported attachment mode");
    p.slot = r.integer<int>();
  } else {
    p.type = Placement::Type::spline;
    p.slot = r.integer<int>();
    p.position = xyz(r);
  }
  const float yaw = r.number();
  const float pitch = version >= 12 ? r.number() : 0;
  const float bank = version >= 12 ? r.number() : 0;
  p.orientation = pose(yaw, pitch, bank);
  if (p.type == Placement::Type::spline) {
    p.spacing = r.number();
    p.distance = r.number();
    if (version >= 12)
      p.tangential = r.integer<int>() == 1;
  }
  auto n = r.integer();
  if (n > 4096)
    r.fail("too many object labels");
  for (Id i = 0; i < n; ++i)
    obj.labels.push_back(r.text());
  return p;
}

// Bare attachment operations have no brackets. Only scan them for definitions
// containing a [new_attachment] block. A new bracketed block ends the sequence.
std::vector<Mat4> read_attachments(const fs::path &file) {
  std::istringstream input(read_text(file));
  std::vector<Mat4> out;
  std::string line;
  bool active = false;
  auto number = [&] {
    std::string token;
    if (!std::getline(input, token))
      throw std::runtime_error("incomplete attachment in " + file.string());
    std::istringstream words(token);
    std::string value;
    words >> value;
    try {
      return numeric(value);
    } catch (const std::invalid_argument &) {
      throw std::runtime_error("invalid attachment in " + file.string());
    }
  };
  while (std::getline(input, line)) {
    if (line.ends_with('\r'))
      line.pop_back();
    if (line.starts_with('[')) {
      active = key(line) == "[new_attachment]";
      if (active)
        out.emplace_back();
    } else if (active) {
      if (line == "attach_trans") {
        const float x = number(), z = number(), y = number();
        out.back() = Mat4::translation({x, y, z}) * out.back();
      } else if (line == "attach_rot_x" || line == "attach_rot_y" ||
                 line == "attach_rot_z") {
        const Point3 axis = line.back() == 'x'   ? Point3{1, 0, 0}
                            : line.back() == 'y' ? Point3{0, 0, 1}
                                                 : Point3{0, 1, 0};
        out.back() = Mat4::rotation(axis, number() * rad) * out.back();
      }
    }
  }
  return out;
}

fs::path texture(const Content &content, const fs::path &dir,
                 const std::string &name) {
  const auto find = [&](std::string_view text) {
    const auto path = platform::path(text);
    auto result = content.find(dir / "texture", path);
    if (result.empty())
      result = content.find("Texture", path);
    // Some installed spline definitions give a root-relative texture path.
    if (result.empty())
      result = content.find(path);
    return result;
  };
  auto result = find(name);
  if (result.empty()) {
    const auto first = name.find_first_not_of(" \t");
    if (first != std::string::npos) {
      const auto last = name.find_last_not_of(" \t");
      if (first || last + 1 != name.size())
        result = find(std::string_view(name).substr(first, last - first + 1));
    }
  }
  return result;
}

} // namespace

Layout read_layout(const fs::path &file, Tile &tile, const std::string *source,
                   std::vector<SegmentRange> *ranges) {
  Layout layout;
  append_layout(file, tile, layout, nullptr, source, ranges);
  return layout;
}

void append_layout(const fs::path &file, Tile &tile, Layout &layout,
                   Changes *changes, const std::string *source,
                   std::vector<SegmentRange> *ranges) {
  Reader r(file, source);
  struct Owner {
    Placement *placement{};
    Spline *spline{};
    Rules *rules{};
    bool missing{};
  } current;
  auto select_spline = [&](std::size_t index) {
    current = {nullptr, &tile.splines.at(index),
               &layout.spline_rules.at(index)};
  };
  auto select_object = [&](std::size_t index) {
    auto &placement = layout.placements.at(index);
    current = {&placement, nullptr, &placement.rules};
  };
  int version = 0;
  std::string tag;
  while (r.tag(tag)) {
    if (tag == "[version]") {
      version = r.integer<int>();
      if (!changes)
        layout.version = version;
      if (version < 11 || version > 14)
        r.fail("supported map versions are 11 through 14");
    } else if (tag == "[spline]" || tag == "[spline_h]") {
      if (!version)
        r.fail("missing map version");
      const auto line = r.line_number() - 1;
      tile.splines.push_back(read_segment(r, version, tag == "[spline_h]"));
      if (ranges)
        ranges->push_back({line, r.line_number(), version});
      layout.spline_rules.emplace_back();
      const auto index = tile.splines.size() - 1;
      select_spline(index);
      if (changes)
        changes->splines.try_emplace(current.spline->id, index);
    } else if (tag == "[object]" || tag == "[attachobj]" ||
               tag == "[splineattachement]" ||
               tag == "[splineattachement_repeater]") {
      if (!version)
        r.fail("missing map version");
      layout.placements.push_back(read_placement(r, tag, version));
      const auto index = layout.placements.size() - 1;
      select_object(index);
      if (changes)
        changes->objects.try_emplace(current.placement->object.id, index);
    } else if (changes && (tag == "[selobject]" || tag == "[selspline]")) {
      if (!version)
        r.fail("missing map version");
      const auto id = r.integer();
      const bool spline = tag == "[selspline]";
      const auto &index = spline ? changes->splines : changes->objects;
      auto found = index.find(id);
      if (found == index.end()) {
        tile.warnings.push_back(file.string() + " missing " + tag + " " +
                                std::to_string(id));
        current = {};
        current.missing = true;
      } else if (spline)
        select_spline(found->second);
      else
        select_object(found->second);
    } else if (changes && tag == "[delete]") {
      if (current.spline)
        changes->removed_splines.insert(current.spline->id);
      else if (current.placement)
        changes->removed_objects.insert(current.placement->object.id);
      else if (!current.missing)
        r.fail("Chrono delete has no owner");
    } else if (changes && tag == "[typ]") {
      const auto path = platform::path(r.text());
      if (current.missing)
        continue;
      if (!current.rules)
        r.fail("Chrono type change has no owner");
      if (key(path.extension().string()) != (current.spline ? ".sli" : ".sco"))
        r.fail("invalid Chrono type replacement");
      if (current.spline)
        current.spline->file = path;
      else
        current.placement->object.file = path;
    } else if (changes && tag == "[relabel]") {
      const auto count = r.integer();
      if (count > 4096)
        r.fail("too many object labels");
      std::vector<std::string> labels;
      for (Id i = 0; i < count; ++i)
        labels.push_back(r.text());
      if (current.missing)
        continue;
      if (!current.placement)
        r.fail("Chrono relabel needs an object");
      current.placement->object.labels = std::move(labels);
    } else if (tag == "[rule]" || tag == "[kill_rule]") {
      if (!current.rules && !current.missing)
        r.fail("path rule has no owner");
      PathRule item{
          r.integer<int>(),
          {key(r.text()), r.number(), version >= 13 ? r.integer<int>() : 0},
          tag == "[kill_rule]"};
      if (current.rules)
        current.rules->push_back(std::move(item));
    } else if (tag == "[varparent]") {
      const auto parent = r.integer();
      if (current.missing)
        continue;
      if (current.placement)
        current.placement->object.variable_parent = parent;
      else if (!changes && !layout.placements.empty())
        layout.placements.back().object.variable_parent = parent;
      else
        r.fail("variable parent has no owner");
    } else if (tag == "[spline_terrain_align]" ||
               tag == "[spline_terrain_align_2]") {
      const auto align = tag == "[spline_terrain_align]" ? 1 : r.integer<int>();
      if (current.missing)
        continue;
      // TMapKachel's reader and object writer both use the original
      // [spline_terrain_align] flag for objects as well as splines.
      if (current.spline)
        current.spline->align_terrain = align;
      else if (current.placement && tag == "[spline_terrain_align]")
        current.placement->object.align_terrain = true;
      else
        r.fail("terrain alignment has no owner");
    } else if (tag == "[align_terrain]") {
      if (current.missing)
        continue;
      if (current.placement)
        current.placement->object.align_terrain = true;
      else if (!changes && !layout.placements.empty())
        layout.placements.back().object.align_terrain = true;
      else
        r.fail("terrain alignment has no owner");
    } else if (tag == "[water]") {
      layout.water = true;
    }
  }
}

// Some walls store paired (x, height) endpoints. Reading them as two
// bounds followed by two heights creates ramps extending into adjacent lanes.
// Require an exact, complete match to the drawn strips, including a vertical
// face, before changing the ordinary interval interpretation.
static bool paired_wall_profile(const SplineDefinition &s) {
  if (!s.paths.empty() || s.heights.size() < 2 ||
      s.heights.size() != s.profiles.size())
    return false;
  bool vertical = false;
  for (std::size_t i = 0; i < s.heights.size(); ++i) {
    const auto &p = s.profiles[i].points;
    const auto &h = s.heights[i];
    if (p.size() != 2 || p[0].x != h.left || p[0].y != h.right ||
        p[1].x != h.y_left || p[1].y != h.y_right)
      return false;
    vertical |= p[0].x == p[1].x && p[0].y != p[1].y;
  }
  return vertical;
}

SplineDefinition read_spline(const Content &content, const fs::path &file) {
  Reader r(file);
  SplineDefinition result;
  std::string tag;
  while (r.tag(tag)) {
    if (tag == "[onlyeditor]")
      result.editor_only = true;
    else if (tag == "[texture]") {
      auto &tex = result.textures.emplace_back().material;
      tex.name = r.text();
      tex.texture = texture(content, file.parent_path(), tex.name);
      if (tex.texture.empty())
        tex.diffuse = {0.52f, 0.52f, 0.52f, 1};
    } else if (tag == "[matl_alpha]" || tag == "[scaletexbylength]" ||
               tag == "[patchwork_chain]") {
      if (result.textures.empty())
        r.fail("expected a spline texture");
      auto &tex = result.textures.back();
      if (tag == "[matl_alpha]") {
        int mode = r.integer<int>();
        tex.material.alpha_test = mode == 1;
        tex.material.blend = mode == 2;
      } else if (tag == "[scaletexbylength]") {
        tex.scale_by_length = true;
      } else {
        tex.patch_length = r.number();
        tex.chain = r.text();
        tex.weights = r.text();
        tex.reversible = r.text();
        if (tex.patch_length <= 0 || tex.chain.size() < 2 ||
            tex.chain.size() > 257 ||
            tex.chain.size() != tex.weights.size() + 1 ||
            tex.reversible.size() != tex.weights.size())
          r.fail("invalid patchwork chain");
      }
    } else if (tag == "[profile]") {
      result.profiles.push_back({r.integer(), {}});
    } else if (tag == "[profilepnt]") {
      if (result.profiles.empty())
        r.fail("expected a profile before a profile point");
      auto &profile = result.profiles.back();
      profile.points.push_back(
          {r.number(), r.number(), r.number(), r.number()});
    } else if (tag == "[heightprofile]") {
      result.heights.push_back(
          {r.number(), r.number(), r.number(), r.number()});
    } else if (tag == "[halfcantwidth]") {
      result.half_cant_width = r.number();
    } else if (tag == "[path]" || tag == "[path_2]") {
      auto &path = result.paths.emplace_back();
      path.kind = r.integer<int>();
      path.x = r.number();
      path.y = r.number();
      path.width = r.number();
      path.direction = r.integer<int>();
      if (tag == "[path_2]")
        path.cant = r.number();
    }
  }
  if (paired_wall_profile(result))
    for (auto &h : result.heights)
      std::swap(h.right, h.y_left);
  if (result.half_cant_width < 0) {
    result.half_cant_width = 0;
    for (const auto &p : result.heights)
      result.half_cant_width =
          std::max({result.half_cant_width, -p.left, p.right});
  }
  for (auto &profile : result.profiles)
    if (profile.texture >= result.textures.size())
      r.fail("profile references a missing texture");
  return result;
}

static std::vector<WaitingPlace> read_waiting_places(const Content &content,
                                                     const fs::path &file,
                                                     const std::string &name) {
  const auto path = content.find(file.parent_path(), platform::path(name));
  if (path.empty())
    throw std::runtime_error("missing passenger cabin " + name);
  Reader cabin(path);
  std::vector<WaitingPlace> places;
  std::string tag;
  while (cabin.tag(tag)) {
    if (tag != "[passpos]")
      continue;
    if (places.size() >= 1000)
      cabin.fail("too many scenery passenger positions");
    const auto position = xzy(cabin);
    const float height = cabin.number();
    const float heading = cabin.number() * rad;
    if (height < 0 || height > 2.5f)
      cabin.fail("invalid passenger seat height");
    places.push_back({position, heading, height});
  }
  return places;
}

ObjectDefinition read_object(const Content &content, const fs::path &file) {
  Reader r(file);
  ObjectDefinition result;
  std::vector<std::pair<int, float>> requests;
  std::string tag;
  bool attachments = false, explicit_mesh = false, animated = false;
  fs::path first_model;
  while (r.tag(tag)) {
    if (tag == "[onlyeditor]")
      result.editor_only = true;
    else if (tag == "[tree]")
      result.tree = true;
    else if (tag == "[surface]")
      result.surface = true;
    else if (tag == "[crossing_heightdeformation]")
      result.deform_approaches = true;
    else if (tag == "[absheight]")
      result.absolute_height = true;
    else if (tag == "[busstop]")
      result.stop = true;
    else if (tag == "[passengercabin]") {
      try {
        result.waiting = read_waiting_places(content, file, r.text());
      } catch (const std::runtime_error &e) {
        // Keep the stop, shelter, collision and paths even if an
        // optional passenger definition is missing or malformed.
        result.waiting_warning = file.string() + ": " + e.what();
      }
    } else if (tag == "[trafficlight]")
      result.traffic_light = true;
    else if (tag == "[helparrow]")
      result.help_arrow = true;
    else if (tag == "[carpark_p]")
      result.carpark_p = true;
    else if (tag == "[depot]")
      result.depot = true;
    else if (tag == "[petrolstation]")
      result.petrolstation = true;
    else if (tag == "[sound]")
      result.sound = true;
    else if (tag == "[new_attachment]")
      attachments = true;
    else if (tag == "[nocollision]")
      result.no_collision = true;
    else if (tag == "[crashmode_pole]")
      result.breakaway = true;
    else if (tag == "[fixed]")
      result.fixed = true;
    else if (tag == "[boundingbox]") {
      result.box_size = xzy(r);
      result.box_centre = xzy(r);
    } else if (tag == "[collision_mesh]") {
      explicit_mesh = true;
      result.collision =
          content.find(file.parent_path() / "model", platform::path(r.text()));
    } else if (tag == "[newanim]")
      animated = true;
    else if (tag == "[mesh]" && first_model.empty())
      first_model = platform::path(r.text());
    else if (tag == "[splinehelper]") {
      SplineHelper helper;
      helper.file = content.find(platform::path(r.text()));
      helper.position = xyz(r);
      helper.heading = r.number();
      if (!helper.file.empty())
        result.approaches.push_back(std::move(helper));
    } else if (tag == "[traffic_lights_group]") {
      result.signals.period = r.number();
    } else if (tag == "[traffic_light]") {
      result.signals.lights.push_back({r.text(), {}});
    } else if (tag == "[phase]" && !result.signals.lights.empty()) {
      result.signals.lights.back().phases.push_back(
          {r.integer<int>(), r.number()});
    } else if (tag == "[traffic_light_stop]") {
      const int signal = r.integer<int>();
      const float at = r.number();
      if (r.integer<int>() != 0 && signal >= 0 && at >= 0)
        requests.emplace_back(signal, at);
    } else if (tag == "[traffic_light_jump]") {
      const int signal = r.integer<int>();
      const float at = r.number();
      const auto demand = r.integer<int>();
      const float destination = r.number();
      if (demand != 0 && signal >= 0 && destination >= 0 && destination < at)
        result.rewinds.push_back({signal, at, destination});
    } else if (tag == "[path]" || tag == "[path_2]") {
      auto &path = result.paths.emplace_back();
      auto &s = path.shape;
      s.start = xzy(r);
      s.heading = r.number();
      s.radius = r.number();
      s.length = r.number();
      s.grade_start = r.number();
      s.grade_end = r.number();
      path.kind = r.integer<int>();
      path.width = r.number();
      path.direction = r.integer<int>();
      path.blinker = r.integer<int>();
      if (tag == "[path_2]") {
        s.cant_start = r.number();
        s.cant_end = r.number();
      }
    } else if (tag == "[use_traffic_light]" && !result.paths.empty()) {
      result.paths.back().signal = r.integer<int>();
    }
  }
  // A train detector can hold the crossing in its road-open phase
  // until a scheduled rail approach requests passage. Only apply a hold
  // for a detector used exclusively by rail paths, never a road call.
  for (auto [signal, at] : requests) {
    if (std::size_t(signal) >= result.signals.lights.size() ||
        at >= result.signals.period)
      continue;
    bool rails = false, other = false;
    for (const auto &path : result.paths)
      if (path.signal == signal) {
        if (path.kind == 2)
          rails = true;
        else
          other = true;
      }
    if (rails && !other && (!result.signals.idle || at < *result.signals.idle))
      result.signals.idle = at;
  }
  // TComplMapObj.ListSnappoints creates endpoints from object paths.
  // The map loader promotes objects with snap points to absolute elevation.
  if (!result.paths.empty())
    result.absolute_height = true;
  if (!explicit_mesh && !first_model.empty() && result.fixed && !animated &&
      !result.no_collision && !result.tree && !result.editor_only &&
      !result.surface && result.box_size.x <= 0) {
    result.collision = content.find(file.parent_path() / "model", first_model);
    result.visual_collision = !result.collision.empty();
  }
  if (attachments)
    result.attachments = read_attachments(file);
  return result;
}

std::vector<GroundLayer> read_ground(const Content &content,
                                     const fs::path &global) {
  Reader r(global);
  std::vector<GroundLayer> layers;
  std::string tag;
  while (r.tag(tag)) {
    if (tag == "[description]") {
      while (key(r.text()) != "[end]") {
      }
    } else if (tag == "[groundtex]") {
      if (layers.size() >= 256)
        r.fail("too many ground layers");
      GroundLayer layer;
      layer.texture = content.find(platform::path(r.text()));
      layer.detail = content.find(platform::path(r.text()));
      layer.resolution_log2 = r.integer<int>();
      layer.scale = r.number();
      layer.detail_scale = r.number();
      layers.push_back(std::move(layer));
    }
  }
  return layers;
}

Mesh make_water(const fs::path &file, float width) {
  std::ifstream in(file, std::ios::binary | std::ios::ate);
  auto word = [&] {
    unsigned char bytes[4]{};
    if (!in.read(reinterpret_cast<char *>(bytes), 4))
      throw std::runtime_error("truncated water grid " + file.string());
    return Id(bytes[0]) | (Id(bytes[1]) << 8) | (Id(bytes[2]) << 16) |
           (Id(bytes[3]) << 24);
  };
  const auto bytes = in.tellg();
  in.seekg(0);
  const Id cells = word(), side = cells + 1;
  if (cells == 0 || cells > 1024 || bytes != 4 + 4 * side * side)
    throw std::runtime_error("invalid water grid " + file.string());
  Mesh mesh;
  auto &material = mesh.materials.emplace_back();
  material.name = "Water";
  material.diffuse = {0.23f, 0.44f, 0.51f, 0.76f};
  material.double_sided = material.blend = true;
  for (Id z = 0; z <= cells; ++z)
    for (Id x = 0; x <= cells; ++x) {
      float y = std::bit_cast<float>(word());
      if (!std::isfinite(y))
        throw std::runtime_error("invalid water height " + file.string());
      float u = float(x) / float(cells), v = float(z) / float(cells);
      mesh.vertices.push_back({{width * u, y, width * v}, {0, 1, 0}, u, v});
      if (x && z) {
        Id i = z * side + x;
        mesh.indices.insert(mesh.indices.end(), {i - side - 1, i, i - side,
                                                 i - side - 1, i - 1, i});
      }
    }
  mesh.parts.push_back({0, static_cast<Id>(mesh.indices.size()), 0});
  return mesh;
}

} // namespace openbus::world::detail
