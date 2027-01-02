#include "model.hpp"
#include "platform/platform.hpp"

#include <charconv>
#include <numbers>
#include <sstream>

namespace openbus::assets::detail {
namespace {

constexpr auto radians = std::numbers::pi_v<float> / 180.0f;

// TComplMapObj's [surface] controls physical contact independently.
RenderStage render_stage(std::string_view value) {
  if (value == "presurface")
    return RenderStage::PreSurface;
  if (value == "surface")
    return RenderStage::Surface;
  if (value == "on_surface")
    return RenderStage::OnSurface;
  if (value == "1")
    return RenderStage::Scenery1;
  if (value == "3")
    return RenderStage::Scenery3;
  if (value == "4")
    return RenderStage::Scenery4;
  return RenderStage::Scenery2;
}

std::shared_ptr<Mesh> tree(const fs::path &texture, float height, float ratio) {
  auto result = std::make_shared<Mesh>();
  Material material;
  material.name = platform::utf8(texture.filename());
  material.texture = texture;
  material.alpha_test = true;
  result->materials.push_back(material);
  const Point3 top{0, height, 0};
  const float half = height * ratio * 0.5f;
  // Three planes limit the worst azimuthal width loss to 1 - cos(30°).
  // Both windings have their own normals so foliage receives overhead
  // light on either side. The supplied alpha already contains the trunk.
  for (int k = 0; k < 3; ++k) {
    const float a = static_cast<float>(k) * 60 * radians;
    const Point3 tangent{std::cos(a), 0, std::sin(a)};
    const auto front = normalized(cross(top, tangent));
    for (int side : {1, -1}) {
      const auto start = static_cast<std::uint32_t>(result->vertices.size());
      for (float row : {0.f, .28f, 1.f}) {
        const float lift = row < .28f ? .07f : (row < 1 ? .23f : 1.15f);
        for (float edge : {-1.f, 1.f}) {
          const auto normal =
              normalized(front * (.58f * static_cast<float>(side)) +
                         tangent * (.54f * edge) + Point3{0, lift, 0});
          result->vertices.push_back({top * row + tangent * (half * edge),
                                      normal, (edge + 1) * .5f, 1 - row});
        }
      }
      for (unsigned row : {0u, 2u}) {
        const auto i = start + row;
        if (side > 0)
          result->indices.insert(result->indices.end(),
                                 {i, i + 2, i + 3, i, i + 3, i + 1});
        else
          result->indices.insert(result->indices.end(),
                                 {i, i + 3, i + 2, i, i + 1, i + 3});
      }
    }
  }
  result->parts.push_back(
      {0, static_cast<std::uint32_t>(result->indices.size()), 0});
  return result;
}

struct Config {
  ModelData &data;
  fs::path path, folder;
  std::istringstream input;
  std::size_t line = 0;
  int level = -1;
  Part *part = nullptr;
  Animation *anim = nullptr;
  MaterialRule *material = nullptr;
  std::unordered_map<std::string, std::size_t> names;

  Config(ModelData &d, const fs::path &p)
      : data(d), path(p), folder(p.parent_path()), input(read_text(p)) {
    // Vehicles sometimes put configuration files in subdirectories of
    // Model while keeping their mesh paths relative to Model itself.
    if (key(p.extension().string()) != ".cfg")
      return;
    for (auto dir = folder;
         dir != d.cache->content.root() && dir != dir.parent_path();
         dir = dir.parent_path()) {
      if (key(platform::utf8(dir.filename())) == "model") {
        folder = dir;
        break;
      }
    }
  }

  bool next(std::string &result) {
    if (!std::getline(input, result))
      return false;
    ++line;
    if (result.ends_with('\r'))
      result.pop_back();
    return true;
  }

  std::string arg(bool allow_brackets = false) {
    std::string out;
    if (!next(out) ||
        (!allow_brackets && out.starts_with('[') && out.ends_with(']')))
      throw std::runtime_error("missing record argument");
    return trim(out);
  }
  bool has_arg() {
    const auto c = input.peek();
    return c != std::char_traits<char>::eof() && c != '[';
  }
  void incomplete(std::string_view name) {
    data.cache->warn(platform::utf8(path) + ":" + std::to_string(line) +
                     ": skipped incomplete " + std::string(name));
  }
  std::string word() {
    auto out = arg();
    out = out.substr(0, out.find_first_of(" \t"));
    if (out.empty())
      throw std::runtime_error("missing value");
    return out;
  }
  int integer() {
    auto s = word();
    int out = 0;
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    if (p != s.data() + s.size() || ec != std::errc{})
      throw std::runtime_error("invalid integer " + s);
    return out;
  }
  float real() { return numeric(word()); }
  Point3 xyz() {
    const float x = real(), z = real(), y = real();
    return {x, y, z};
  }

  void add_mesh() {
    if (data.parts.size() >= 65535)
      throw std::runtime_error("too many model components");
    part = &data.parts.emplace_back();
    part->lod = level;
    anim = nullptr;
    material = nullptr;
  }

  void read_tree() {
    const auto name = arg();
    const float low = real(), high = real(), narrow = real(), wide = real();
    if (low == 0 && high == 0 && narrow == 0 && wide == 0)
      return;
    if (!(low > 0 && high > 0 && narrow > 0 && wide > 0 && low < 10000 &&
          high < 10000 && narrow < 100 && wide < 100))
      throw std::runtime_error("bad tree dimensions");
    const auto texture = data.cache->texture(path, platform::path(name));
    data.info.tree = true;
    data.info.tree_range =
        ModelInfo::TreeRange{std::min(low, high), std::max(low, high),
                             std::min(narrow, wide), std::max(narrow, wide)};
    add_mesh();
    part->attempted = true;
    if (texture.empty()) {
      part->missing_textures.push_back(platform::path(name));
      data.cache->warn(platform::utf8(path) + ": missing tree texture " + name);
      ++data.failed;
      return;
    }
    const float height = (low + high) * 0.5f, ratio = (narrow + wide) * 0.5f;
    part->geometry.mesh = tree(texture, height, ratio);
    auto &rule = part->rules.emplace_back();
    rule.index = 0;
    rule.binding.clamp = true;
    if (!data.info.bounds) {
      const float w = height * ratio * 0.5f;
      data.info.bounds = Bounds{{-w, 0, -w}, {w, height, w}};
    }
  }

  void read_text_texture(bool enhanced) {
    auto &out = data.info.text_textures.emplace_back();
    out.variable = key(arg());
    out.font = arg();
    out.width = integer();
    out.height = integer();
    out.full_color = integer() != 0;
    for (auto &channel : out.rgb)
      channel = integer();
    if (enhanced) {
      out.orientation = integer();
      out.grid = integer();
    }
  }

  void read_change_group() {
    auto &change = data.changes.emplace_back();
    change.name = arg();
    change.owner = folder;
    if (key(platform::utf8(change.owner.filename())) == "model")
      change.owner = change.owner.parent_path();
    change.folder = platform::path(arg());
    change.mode = integer();
  }

  EmitterValue emitter_value() {
    const auto token = word();
    if (token.starts_with("--"))
      throw std::runtime_error("missing particle parameter");
    try {
      return {numeric(token), {}};
    } catch (const std::invalid_argument &) {
      if (token.front() == '-' || token.front() == '+' ||
          (token.front() >= '0' && token.front() <= '9'))
        throw std::runtime_error("invalid particle value");
      return {0, key(token)};
    }
  }

  void read_emitter(bool legacy) {
    auto &list = data.info.emitters;
    if (list.size() >= 1024)
      throw std::runtime_error("too many particle emitters");
    Emitter e;
    e.position = xyz();
    e.direction = normalized(xyz());
    e.lod = level;
    if (legacy) {
      e.speed.mean = emitter_value();
      e.speed.variation = emitter_value();
      for (auto *field : {&e.frequency, &e.lifetime, &e.drag, &e.gravity,
                          &e.size, &e.growth, &e.alpha})
        field->mean = emitter_value();
      // The legacy loader advances two lines from alpha to red.
      // This reserved argument is not an alpha endpoint.
      arg();
      for (auto &channel : e.color)
        channel.mean = emitter_value();
    }
    list.push_back(std::move(e));
  }

  void emitter_option(const std::string &name) {
    auto &e = data.info.emitters.back();
    const auto range = [&]() {
      return EmitterRange{emitter_value(), emitter_value()};
    };
    if (name == "--ps_veloc--" || name == "--ps_veloc_constvar--") {
      e.speed = range();
      e.constant_spread = name == "--ps_veloc_constvar--";
    } else if (name == "--ps_freq--")
      e.frequency = range();
    else if (name == "--ps_instexplosion_partcount--") {
      e.burst = true;
      e.frequency = range();
    } else if (name == "--ps_livetime--")
      e.lifetime = range();
    else if (name == "--ps_emitter_livetime--")
      e.duration = range();
    else if (name == "--ps_brakefactor--")
      e.drag = range();
    else if (name == "--ps_g--")
      e.gravity = range();
    else if (name == "--ps_size_start--")
      e.size = range();
    else if (name == "--ps_size_grow--")
      e.growth = range();
    else if (name == "--ps_alpha_initial--")
      e.alpha = range();
    else if (name == "--ps_alpha_final--")
      e.alpha_end = range();
    else if (name == "--ps_rgb--" || name == "--ps_hsv--") {
      e.hsv = name == "--ps_hsv--";
      for (auto &value : e.color)
        value = range();
    } else if (name == "--ps_calcdist--")
      e.distance = std::clamp(real(), 0.f, 1000.f);
    else if (name == "--ps_emissive--")
      e.emissive = true;
    else if (name == "--ps_bitmap--") {
      arg();
      integer();
    } else if (name == "--ps_waitforparentdeath--")
      e.attached = true;
    else if (name == "[ps_attachto]") {
      e.attached = true;
      integer();
      integer();
      integer();
    }
  }

  bool particle_record(const std::string &tag) {
    const auto start = input.tellg();
    const auto before = line;
    try {
      if (tag == "[smoke]" || tag == "[particle_emitter]")
        read_emitter(tag == "[smoke]");
      else
        emitter_option(tag);
      return true;
    } catch (const std::exception &) {
      input.clear();
      input.seekg(start);
      line = before;
      incomplete(tag);
      return false;
    }
  }

  void turnout_record(bool conductor) {
    auto &segments = data.info.turnout;
    const auto start = input.tellg();
    const auto before = line;
    try {
      if (conductor) {
        const float offset = real();
        if (!segments.empty() && std::abs(offset) > .95f &&
            std::abs(offset) < 1.8f)
          segments.back().conductor = offset;
        return;
      }
      ModelInfo::RailSegment segment;
      segment.start = xyz();
      segment.heading = real() * radians;
      segment.radius = real();
      segment.length = real();
      const float grade_start = real(), grade_end = real();
      if (integer() == 2 && grade_start == 0 && grade_end == 0 &&
          segments.size() < 6)
        segments.push_back(segment);
    } catch (const std::exception &) {
      input.clear();
      input.seekg(start);
      line = before;
      incomplete(conductor ? "third_rail" : "rail path");
    }
  }

  void read_light(const std::string &tag) {
    // An optional malformed light must not consume a following [mesh].
    const auto start = input.tellg();
    const auto before = line;
    AttachedLight entry;
    auto &lamp = entry.light;
    const auto color = [&]() { return Point3{real(), real(), real()} / 255; };
    try {
      if (tag == "[maplight]") {
        lamp.kind = LightKind::Map;
        lamp.omni = true;
        lamp.position = xyz();
        lamp.color = {real(), real(), real()};
        lamp.radius = real();
      } else if (tag == "[interiorlight]") {
        lamp.kind = LightKind::Interior;
        lamp.omni = true;
        lamp.variable = key(arg());
        lamp.radius = real();
        lamp.color = color();
        lamp.position = xyz();
      } else if (tag == "[spotlight]") {
        lamp.kind = LightKind::Spot;
        lamp.position = xyz();
        lamp.direction = normalized(xyz(), {0, 0, 1});
        lamp.color = color();
        lamp.radius = real();
        lamp.inner_deg = real();
        lamp.outer_deg = real();
        lamp.cone = true;
      } else {
        const bool extended = tag == "[light_enh_2]";
        lamp.position = xyz();
        if (extended) {
          lamp.direction = normalized(xyz(), {0, 0, 1});
          lamp.up = normalized(xyz(), {0, 1, 0});
          lamp.omni = integer() != 0;
          lamp.rotating = integer();
        } else {
          lamp.omni = true;
          lamp.rotating = 2;
        }
        lamp.color = color();
        lamp.size = real();
        if (extended) {
          lamp.inner_deg = real();
          lamp.outer_deg = real();
        }
        lamp.variable = key(arg());
        lamp.intensity = real();
        lamp.depth_offset = real();
        lamp.flags = integer();
        if (extended)
          lamp.cone = integer() != 0;
        lamp.time_constant = real();
        const auto saved = input.tellg();
        std::string text;
        if (next(text)) {
          const auto name = trim(text);
          const auto ext = key(platform::path(name).extension().string());
          if (ext == ".bmp" || ext == ".dds" || ext == ".tga" ||
              ext == ".png" || ext == ".jpg")
            lamp.texture = data.cache->texture(path, platform::path(name));
          else {
            input.clear();
            input.seekg(saved);
            --line;
          }
        }
        data.info.light_positions.push_back(lamp.position);
        if (extended && key(path.extension().string()) == ".sco" &&
            (lamp.variable == "red" || lamp.variable == "yellow" ||
             lamp.variable == "green" || lamp.variable == "green_arrow" ||
             lamp.variable == "walk" || lamp.variable == "dontwalk"))
          data.info.signal_lenses.push_back(
              {lamp.position, lamp.direction, lamp.variable, lamp.color});
      }
      lamp.index = data.light_counts[static_cast<unsigned>(lamp.kind)]++;
      if (lamp.kind != LightKind::Map) {
        entry.lod = level;
        if (part)
          entry.part = data.parts.size() - 1;
      }
      data.attachments.push_back(std::move(entry));
      data.info.has_lights = true;
    } catch (const std::exception &e) {
      data.cache->warn(platform::utf8(path) + ":" + std::to_string(before) +
                       ": skipped " + tag + " " + e.what());
      input.clear();
      input.seekg(start);
      line = before;
    }
  }

  void read_animation(const std::string &op) {
    if (op == "origin_trans") {
      anim->origin = anim->origin * Mat4::translation(xyz());
    } else if (op == "origin_from_mesh") {
      anim->mesh_origin = true;
      anim->origin = {};
    } else if (op == "origin_rot_x" || op == "origin_rot_y" ||
               op == "origin_rot_z") {
      Point3 axis{1, 0, 0};
      if (op.back() == 'y')
        axis = {0, 0, 1};
      if (op.back() == 'z')
        axis = {0, 1, 0};
      anim->origin = anim->origin * Mat4::rotation(axis, real() * radians);
    } else if (op == "anim_rot" || op == "anim_trans") {
      const auto variable = key(arg());
      // An abandoned animation can precede more origin commands (E200 MMC).
      if (variable.empty()) {
        incomplete(op);
        return;
      }
      const auto factor = has_arg() ? arg() : std::string{};
      if (factor.empty()) {
        incomplete(op);
        return;
      }
      anim->factor = numeric(factor.substr(0, factor.find_first_of(" \t")));
      anim->variable = variable;
      anim->translation = op == "anim_trans";
    } else if (op == "offset")
      anim->offset = real();
    else if (op == "maxspeed")
      anim->maxspeed = real();
    else if (op == "delay")
      anim->delay = real();
  }

  void read_material(const std::string &tag) {
    auto &bind = material->binding;
    if (tag == "[matl_item]") {
      // Retain the target of [matl_change] across its numbered choices.
      MaterialRule next;
      next.target = material->target;
      next.occurrence = material->occurrence;
      next.selector = material->selector;
      next.state = material->state + 1;
      material = &part->rules.emplace_back(std::move(next));
    } else if (tag == "[matl_alpha]")
      material->alpha = integer();
    else if (tag == "[alphascale]")
      material->opacity = key(arg());
    else if (tag == "[matl_allcolor]") {
      for (float &v : material->colors.emplace())
        v = real();
    } else if (tag == "[matl_nozwrite]")
      bind.depth_write = false;
    // The reader stores noZCheck (+0x5e), but LoadMaterial only
    // changes ZWRITEENABLE from +0x5d. A depth-test override here
    // lets distant parking shadows draw on top of nearby buses.
    else if (tag == "[matl_nozcheck]")
      return;
    else if (tag == "[matl_texadress_clamp]" ||
             tag == "[matl_texaddress_clamp]") {
      bind.clamp = true;
      bind.border.reset();
    } else if (tag == "[matl_texadress_border]") {
      // The four file bytes fill a D3DCOLOR from least to most
      // significant. Convert BGRA to the renderer's straight RGBA.
      std::array<std::uint8_t, 4> color;
      for (auto i : {2u, 1u, 0u, 3u})
        color[i] = static_cast<std::uint8_t>(std::clamp(integer(), 0, 255));
      bind.border = color;
      bind.clamp = false;
    } else if (tag == "[matl_nightmap]")
      bind.night_map = platform::path(arg());
    else if (tag == "[matl_lightmap]") {
      auto map = platform::path(arg());
      auto variable = has_arg() ? key(arg()) : std::string{};
      if (bind.light_map.empty()) {
        bind.light_map = std::move(map);
        material->light = std::move(variable);
      } else if (material->extra_lights.size() < 3) {
        // The original shader exposes four independent switches.
        // An SD double-decker can light each deck separately.
        material->extra_lights.emplace_back(std::move(map),
                                            std::move(variable));
      }
    } else if (tag == "[matl_envmap]") {
      const auto name = arg();
      if (!has_arg())
        incomplete(tag);
      else {
        bind.reflection = real();
        bind.environment = platform::path(name);
      }
    } else if (tag == "[matl_envmap_mask]")
      bind.environment_mask = platform::path(arg());
    else if (tag == "[matl_bumpmap]") {
      bind.bump_map = platform::path(arg());
      bind.bump = real();
    } else if (tag == "[matl_transmap]") {
      const auto name = arg();
      material->empty_transmap = name.empty();
      if (key(name).starts_with("\\s:")) {
        const auto end = name.data() + name.size();
        auto [p, ec] =
            std::from_chars(name.data() + 3, end, bind.script_alpha_index);
        if (ec != std::errc{} || p != end || bind.script_alpha_index < 0)
          throw std::runtime_error("invalid script alpha index");
      } else
        bind.transparency = platform::path(name);
    } else if (tag == "[matl_freetex]") {
      const auto target = key(arg());
      auto variable = key(arg());
      if (!bind.light_map.empty() &&
          target == key(platform::utf8(bind.light_map)))
        bind.light_texture_variable = std::move(variable);
      else
        bind.texture_variable = std::move(variable);
    } else if (tag == "[usetexttexture]")
      bind.text_index = integer();
    else if (tag == "[usescripttexture]")
      bind.script_index = integer();
    else if (tag == "[texcoordtransx]")
      material->u_offset = key(arg());
    else if (tag == "[texcoordtransy]")
      material->v_offset = key(arg());
  }

  void read_part(const std::string &tag) {
    if (tag == "[mesh_ident]")
      names[key(arg())] = data.parts.size() - 1;
    else if (tag == "[setbone]" &&
             key(data.info.source.extension().string()) == ".hum") {
      const auto name = key(arg());
      part->bones[name] = integer();
    } else if (tag == "[animparent]") {
      const auto name = key(arg());
      const auto found = names.find(name);
      if (found == names.end() || found->second + 1 >= data.parts.size())
        data.cache->warn(platform::utf8(path) +
                         ": missing earlier animation parent " + name);
      else
        part->parent = found->second;
    } else if (tag == "[viewpoint]")
      part->view = integer();
    else if (tag == "[visible]") {
      const auto variable = key(arg());
      if (!has_arg())
        incomplete(tag);
      else {
        part->visible_value = integer();
        part->visible = variable;
      }
    } else if (tag == "[mouseevent]")
      part->event = arg();
    else if (tag == "[onlyeditor]" || tag == "[isshadow]")
      part->excluded = true;
    else if (tag == "[newanim]") {
      anim = &part->animations.emplace_back();
      anim->slot = data.slots++;
    } else if (tag == "[matl]" || tag == "[matl_change]") {
      material = &part->rules.emplace_back();
      material->target = key(arg());
      material->occurrence = integer();
      if (tag == "[matl_change]" && has_arg())
        material->selector = key(arg());
    } else if (material)
      read_material(tag);
  }

  void parse(const std::string &ext) {
    std::string raw;
    bool linked = false, attachment = false, emitter = false;
    const bool turnout =
        ext == ".sco" && key(platform::utf8(path.stem())).starts_with("ew190_");
    if (ext == ".hum")
      data.info.stride = 1.4f;
    while (next(raw)) {
      // Indented example blocks and prose are common in vehicle files.
      if (raw.empty() || raw.front() == ' ' || raw.front() == '\t')
        continue;
      if (!raw.starts_with('[')) {
        if (emitter && raw.starts_with("--"))
          particle_record(key(trim(raw)));
        else if (anim)
          read_animation(key(trim(raw)));
        else if (attachment && key(trim(raw)) == "attach_trans") {
          attachment = false;
          const auto start = input.tellg();
          const auto before = line;
          try {
            const auto v = xyz();
            if (std::abs(v.y) < .001f &&
                (std::abs(v.x) < .001f || std::abs(v.z) < .001f))
              data.info.module_spacing = {std::abs(v.x), 0, std::abs(v.z)};
          } catch (const std::exception &) {
            input.clear();
            input.seekg(start);
            line = before;
            incomplete("attach_trans");
          }
        }
        continue;
      }
      const auto tag = key(raw.substr(0, raw.find(']') + 1));
      anim = nullptr;
      if (emitter && tag == "[ps_attachto]") {
        particle_record(tag);
        continue;
      }
      emitter = false;
      attachment = ext == ".sco" && tag == "[new_attachment]" &&
                   length(data.info.module_spacing) == 0;
      if (tag == "[friendlyname]") {
        data.info.name = arg(true);
        if (ext == ".bus" || ext == ".ovh")
          data.info.name += " " + arg(true);
      } else if (tag == "[groups]") {
        const auto count = integer();
        if (count < 0 || count > 256)
          throw std::runtime_error("bad group count");
        for (int i = 0; i < count; ++i)
          data.info.groups.push_back(arg(true));
      } else if (tag == "[boundingbox]") {
        const auto half = xyz() * 0.5f, centre = xyz();
        data.info.bounds = Bounds{centre - half, centre + half};
      } else if (tag == "[seatheight]")
        data.info.seat_height = real();
      else if (tag == "[humangeom]") {
        data.human.feet_distance = real();
        data.info.height = real();
      } else if (tag == "[links]" && ext == ".hum") {
        auto &rig = data.human;
        rig.hip = xyz();
        rig.knee = xyz();
        const float waist_z = real(), waist_y = real();
        rig.waist = {0, waist_y, waist_z};
        rig.shoulder = xyz();
        rig.elbow = xyz();
        const float neck_z = real(), neck_y = real();
        rig.neck = {0, neck_y, neck_z};
        rig.wrist = xyz();
        rig.finger = xyz();
        rig.linked = true;
      } else if (tag == "[walk_param]" && ext == ".hum") {
        data.info.stride = real();
        data.human.arm_angle = real();
        data.human.arm_swing = real();
        data.human.hip_swing = real();
        data.human.waist_swing = real();
      } else if (tag == "[fixed]")
        data.info.fixed = true;
      else if (tag == "[surface]")
        data.info.surface = true;
      else if (tag == "[rendertype]" && ext == ".sco")
        data.info.render_stage = render_stage(key(arg()));
      else if (tag == "[nomaplighting]")
        data.info.receives_map_light = false;
      else if (turnout && (tag == "[path]" || tag == "[third_rail]"))
        turnout_record(tag == "[third_rail]");
      else if (tag == "[smoke]" || tag == "[particle_emitter]")
        emitter = particle_record(tag);
      else if (tag == "[nightmapmode]" && ext == ".sco") {
        if (!has_arg()) {
          incomplete("NightMapMode");
          continue;
        }
        try {
          const int mode = integer();
          if (mode >= 0 && mode <= 4)
            data.info.night_mode = mode;
          else
            incomplete("NightMapMode");
        } catch (const std::runtime_error &) {
          incomplete("NightMapMode");
        }
      } else if (tag == "[light_enh_2]" || tag == "[light_enh]" ||
                 tag == "[interiorlight]" || tag == "[spotlight]" ||
                 tag == "[maplight]")
        read_light(tag);
      else if (tag == "[ctc]")
        read_change_group();
      else if (tag == "[ctctexture]" && !data.changes.empty()) {
        const auto slot = key(arg());
        data.changes.back().slots[slot].push_back(key(arg()));
      } else if (tag == "[tree]")
        read_tree();
      else if (tag == "[onlyeditor]" && !part)
        data.info.editor_only = true;
      else if (tag == "[helparrow]")
        data.info.helper_arrow = true;
      else if (tag == "[texttexture]" || tag == "[texttexture_enh]")
        read_text_texture(tag == "[texttexture_enh]");
      else if (tag == "[scripttexture]") {
        const int width = integer(), height = integer();
        data.info.script_textures.emplace_back(width, height);
      } else if (tag == "[model]" && (ext == ".bus" || ext == ".ovh" ||
                                      ext == ".hum" || ext == ".sco")) {
        const auto file = data.cache->content.require(path.parent_path(),
                                                      platform::path(arg()));
        if (key(file.extension().string()) != ".cfg")
          throw std::runtime_error("expected model CFG");
        if (linked)
          throw std::runtime_error("multiple model configs in vehicle file");
        Config nested(data, file);
        try {
          nested.parse(".cfg");
        } catch (const std::exception &e) {
          throw std::runtime_error(platform::utf8(file) + ":" +
                                   std::to_string(nested.line) + ": " +
                                   e.what());
        }
        linked = true;
      } else if (tag == "[lod]") {
        data.info.lod_thresholds.push_back(real());
        level = static_cast<int>(data.info.lod_thresholds.size()) - 1;
        part = nullptr;
        material = nullptr;
      } else if (tag == "[mesh]") {
        add_mesh();
        part->folder = folder;
        if (ext == ".sco")
          part->folder /= "Model";
        part->filename = platform::path(arg());
      } else if (part)
        read_part(tag);
    }
    if ((ext == ".bus" || ext == ".ovh" || ext == ".hum") && !linked &&
        data.parts.empty())
      throw std::runtime_error("no vehicle model reference");
  }
};

} // namespace

std::shared_ptr<ModelData> read_model(std::shared_ptr<Cache> cache,
                                      const fs::path &path) {
  auto result = std::make_shared<ModelData>();
  result->cache = std::move(cache);
  result->info.source = path;
  const auto ext = key(path.extension().string());
  if (ext == ".o3d" || ext == ".x") {
    auto &entry = result->parts.emplace_back();
    entry.folder = path.parent_path();
    entry.filename = path.filename();
  } else if (ext == ".sco" || ext == ".bus" || ext == ".cfg" || ext == ".ovh" ||
             ext == ".hum") {
    Config config(*result, path);
    try {
      config.parse(ext);
    } catch (const std::exception &e) {
      throw std::runtime_error(platform::utf8(path) + ":" +
                               std::to_string(config.line) + ": " + e.what());
    }
  } else
    throw std::runtime_error(platform::utf8(path) + ": unsupported model type");
  auto &info = result->info;
  info.mesh_count = result->parts.size();
  if (ext == ".sco") {
    const auto check_flash = [&](const std::string &channel) {
      info.roadwork_flash |= channel == "rw_flash";
    };
    for (const auto &lamp : result->attachments)
      check_flash(lamp.light.variable);
    info.summer_only = !result->parts.empty();
    for (const auto &part : result->parts) {
      part.each_layout_input(check_flash);
      const bool summer = part.visible == "sommerhalbjahr";
      info.scenery_updates |= summer;
      info.summer_only &= summer && part.visible_value == 1;
      for (const auto &a : part.animations) {
        check_flash(a.variable);
        if (a.variable == "clock_hand_hour" ||
            a.variable == "clock_hand_minute")
          info.clock_hands = true;
      }
      for (const auto &r : part.rules) {
        if (r.u_offset == "rolltreppe" || r.v_offset == "rolltreppe")
          info.escalator_rate =
              key(platform::utf8(path.stem())) == "u-bhf ruhleben" ? -.05f
                                                                   : .05f;
        if (!r.binding.light_map.empty() &&
            (r.light == "nightlighta" || r.selector == "nightlighta" ||
             std::ranges::any_of(r.extra_lights, [](const auto &entry) {
               return entry.second == "nightlighta";
             })))
          info.scenery_updates = true;
      }
    }
    info.scenery_updates |= info.clock_hands || info.escalator_rate != 0;
  }
  return result;
}

} // namespace openbus::assets::detail
