#include "standins.hpp"
#include "detail.hpp"
#include "geometry.hpp"
#include "masonry.hpp"
#include "platform/platform.hpp"

#include <numbers>

namespace openbus::assets {
namespace {

// Deliberately original low-detail scenery. Only descriptive metadata enters
// this builder. No access to the filesystem or a source mesh is needed.
using Color = unsigned;
constexpr Color trim = 0xe4e4d9, glass = 0x536b78, shade = 0x384754,
                roof = 0x594e46;
constexpr Color occupied_window = 0x607788, dim_window = 0x455665,
                diffuser = 0xe6dfc9;
constexpr Color stop_label = 0xfefefe;
constexpr Color iron = 0x394247, steel = 0x80898c, concrete = 0xa19e94,
                timber = 0x875337;
constexpr Color red = 0xbd3028, yellow = 0xf0bc32, blue = 0x1a5899,
                white = 0xf3f2e8;
using detail::SurfaceArt;
using geometry::turn;
using geometry::x;
using geometry::y;
using geometry::z;
constexpr Color pane_clear = 0xe6f1fe, pane_shade = 0x90b1c7,
                pane_lit = 0xfdfff9, pane_dim = 0xe1ebfa, entry = 0xfaf9ee;

struct Builder : geometry::Builder {
  unsigned variation = 0;
  struct Mapping {
    std::uint32_t material;
    float width, height;
    bool roof;
  };
  std::vector<Mapping> mappings;
  void tile(Color colour, SurfaceArt surface, float width, float height) {
    const auto id = material(colour);
    const bool sloped = surface == SurfaceArt::Roof ||
                        surface == SurfaceArt::Umber ||
                        surface == SurfaceArt::Slate;
    auto &m = mesh->materials.at(id);
    m.texture = detail::surface_key(surface);
    if (sloped)
      m.diffuse = {1, 1, 1, 1};
    else
      for (unsigned i = 0; i < 3; ++i)
        m.diffuse[i] = std::min(1.f, 1.2f * std::pow(m.diffuse[i], 1.7f));
    mappings.push_back({id, width, height, sloped});
  }
  void map_tiles() {
    for (const auto &repeat : mappings)
      for (std::size_t i = 0; i < selection.size(); ++i) {
        if (selection[i] != repeat.material)
          continue;
        for (std::size_t j = 3 * i; j < 3 * i + 3; ++j) {
          auto &vertex = mesh->vertices.at(mesh->indices.at(j));
          const auto p = vertex.position, n = vertex.normal;
          vertex.u = (std::abs(n.x) > .7f ? p.z : p.x) / repeat.width;
          if (repeat.roof && std::abs(n.y) > .15f)
            vertex.v = std::abs(p.z / n.y) / repeat.height;
          else
            vertex.v = -(std::abs(n.y) > .7f ? p.z : p.y) / repeat.height;
        }
      }
  }
  Builder() {
    decorate = [](Material &m, Color rgb) {
      if (rgb == pane_clear || rgb == pane_shade || rgb == pane_lit ||
          rgb == pane_dim) {
        m.texture = detail::surface_key(SurfaceArt::Panes);
        m.specular = {.085f, .095f, .106f};
        m.power = 38;
      } else if (rgb == entry)
        m.texture = detail::surface_key(SurfaceArt::Entrance);
      if (rgb == occupied_window || rgb == pane_lit)
        m.name = "room";
      else if (rgb == dim_window || rgb == pane_dim)
        m.name = "curtain";
      else if (rgb == diffuser)
        m.name = "lamp";
      else if (rgb == stop_label) {
        m.name = "stop_label";
        m.blend = true;
      }
      if (rgb == steel || rgb == iron || rgb == glass ||
          rgb == occupied_window || rgb == dim_window) {
        m.specular =
            rgb == iron ? Point3{.09f, .09f, .09f} : Point3{.24f, .25f, .27f};
        m.power = rgb == glass ? 48.f : 17.f;
      }
    };
  }
};

bool group(const ModelInfo &info, std::string_view name) {
  return std::any_of(info.groups.begin(), info.groups.end(),
                     [name](const std::string &s) { return key(s) == name; });
}

// Keep variations stable across runs, platforms, tile order and camera moves.
unsigned variant(std::string_view name) {
  unsigned n = 0;
  for (char c : name)
    n = n * 31 + static_cast<unsigned char>(c);
  return n;
}

void facade(Builder &b, Point3 normal, float edge, float length, int floors,
            int columns, bool entrance) {
  const auto horizontal = normal.x != 0 ? z : x;
  const float step = length / static_cast<float>(columns);
  for (int level = 0; level < floors; ++level) {
    for (int col = 0; col < columns; ++col) {
      const auto side =
          horizontal * (step * (static_cast<float>(col) + 0.5f) - length / 2);
      const auto base = side + y * (2.85f * static_cast<float>(level));
      const auto at = [&](float h, float d) {
        return base + normal * (edge + d) + y * h;
      };
      if (entrance && level == 0 && col == columns / 2) {
        b.panel(at(1.24f, .046f), horizontal * .66f, y * 1.15f, normal, entry);
        b.box(at(.09f, .32f), horizontal * 1.6f + y * .18f + normal * .7f,
              concrete);
        b.box(at(2.48f, .39f), horizontal * 1.9f + y * .14f + normal * .88f,
              roof);
        b.box(at(2.393f, .49f), horizontal * .51f + y * .038f + normal * .21f,
              diffuser);
        b.post(at(1.06f, .096f) + horizontal * .393f,
               at(1.14f, .096f) + horizontal * .393f, .02f, steel, 6);
        b.panel(at(1.45f, .061f) - horizontal * .255f, horizontal * .146f,
                y * .035f, normal, steel);
        continue;
      }
      const unsigned pane =
          b.variation + static_cast<unsigned>(col * 13 + level * 17) +
          (normal.x != 0 ? 11u : 3u) + (normal.x + normal.z < 0 ? 7u : 0u);
      const auto tint = pane % 5 == 0   ? pane_lit
                        : pane % 7 == 0 ? pane_dim
                        : pane % 4 == 0 ? pane_shade
                                        : pane_clear;
      const auto first = b.mesh->vertices.size();
      b.panel(at(1.62f, .036f), horizontal * .76f, y * .83f, normal, tint);
      for (auto &v : std::span{b.mesh->vertices}.subspan(first)) {
        v.u = (float((pane % 4) * 128 + 4) + 120 * v.u) / 512;
        v.v = (float(((pane / 4) % 4) * 128 + 4) + 120 * v.v) / 512;
      }
      // A narrow projecting sill catches the light. The atlas
      // supplies the inner frames without stacking coplanar quads.
      const auto ledge = at(.793f, .087f);
      b.panel(ledge, horizontal * .793f, normal * .087f, y, trim);
      b.panel(ledge + normal * .087f - y * .035f, horizontal * .793f, y * .035f,
              normal, concrete);
    }
  }
}

void pitched_roof(Builder &b, float w, float d, float h, float rise, Color wall,
                  Color tile) {
  for (float side : {-1.f, 1.f}) {
    const auto edge = x * (side * w);
    b.polygon(edge + y * h - z * d, edge + y * (h + rise), edge + y * h + z * d,
              side * x, wall);
    const auto top = y * (h + rise),
               eave = y * (h - .10f) + z * (side * (d + .27f));
    const auto extension = x * (w + .24f);
    b.quad(top - extension, top + extension, eave + extension, eave - extension,
           y, tile);
    b.box(eave, {2 * w + .49f, .18f, .16f}, roof);
  }
  b.box({0, h + rise + .03f, 0}, {2 * w + .55f, .13f, .21f}, tile);
}

// A [smoke] source describes the opening of a stack independently of the
// mesh. Keep the cap inside the roof and hide the foot inside the building.
constexpr Color outlet = 0x221d1a;
void smoke_port(Builder &b, Point3 tip) {
  b.material(outlet, "smoke_port");
  b.panel(tip - y * .014f, x * .19f, z * .19f, y, outlet);
}

bool chimneys(Builder &b, const ModelInfo &info, float w, float d, float h,
              float rise = 0) {
  std::vector<Point3> ports;
  for (const auto &e : info.emitters) {
    if (!e.supported() || e.emissive || e.frequency.mean.constant <= 0 ||
        e.direction.y < .65f)
      continue;
    const auto p = e.position;
    if (std::abs(p.x) > w - .39f || std::abs(p.z) > d - .39f)
      continue;
    const float surface = h + rise * (1 - std::abs(p.z) / (d + .27f));
    if (p.y < surface + .32f || p.y > surface + 5.9f || ports.size() >= 8)
      continue;
    if (std::any_of(ports.begin(), ports.end(),
                    [&](Point3 q) { return length(p - q) < .74f; }))
      continue;
    ports.push_back(p);
    const float column = p.y - surface + .48f;
    b.box(p - y * (.15f + column * .5f), {.72f, column, .67f}, 0x936854);
    b.box(p - y * .09f, {.86f, .13f, .79f}, roof);
    smoke_port(b, p);
  }
  return !ports.empty();
}

// Compose a stepped plinth with a bronze plaque and two low, sheltered
// braziers. The public emitter list positions both bowls and the smoke.
void memorial(Builder &b, const ModelInfo &info) {
  b.box(y * (-.07f), {13.2f, .48f, 4.65f}, concrete);
  b.box(y * .241f, {12.6f, .15f, 4.08f}, trim);
  b.box(y * .43f, {8.4f, .25f, 3.4f}, concrete);
  b.box(y * 1.58f - z * .45f, {6.4f, 2.17f, 1.55f}, 0x998a7c);
  b.box(y * 2.72f - z * .45f, {6.8f, .18f, 1.9f}, trim);
  b.box(y * 2.68f - z * .45f, {1.66f, 5.2f, 1.88f}, concrete);
  b.box(y * 5.32f - z * .45f, {1.84f, .19f, 2.06f}, trim);
  for (float side : {-1.f, 1.f}) {
    b.panel(x * (side * 1.98f) + y * 1.53f + z * .34f, x * .86f, y * .58f, z,
            0x485550);
    for (int line = 0; line < 5; ++line)
      b.panel(x * (side * 1.98f) +
                  y * (1.92f - .19f * static_cast<float>(line)) + z * .36f,
              x * (line == 0 ? .32f : .61f), y * .018f, z, 0xaf9263);
  }
  int bowls = 0;
  for (const auto &e : info.emitters) {
    if (!e.supported() || !e.emissive || ++bowls > 2)
      continue;
    const auto p = e.position;
    if (!(p.y > 1.5f && p.y < 5 && std::abs(p.x) < 6 && std::abs(p.z) < 1.6f))
      continue;
    b.box({p.x, p.y * .5f, p.z}, {.64f, p.y - .52f, .64f}, concrete);
    b.box({p.x, .42f, p.z}, {.93f, .29f, .93f}, trim);
    b.box(p - y * .36f, {.84f, .21f, .84f}, trim);
    b.post(p - y * .27f, p - y * .12f, .42f, iron, 12);
    b.post(p - y * .13f, p - y * .03f, .55f, iron, 12);
    smoke_port(b, p);
  }
}

void depot(Builder &b, const ModelInfo &info, const std::string &stem) {
  const bool barn = stem.starts_with("ddr_barn_");
  const bool hut = stem.starts_with("ddr_concretebarracks");
  const bool metal = stem.ends_with("_schlosserei");
  const auto size = b.variation % 4u;
  const float width = hut     ? (stem.find("70") != stem.npos ? 70.f : 45.f)
                      : metal ? 31.f
                      : barn  ? 16.f + static_cast<float>(size) * 2.25f
                              : 30.f;
  const float depth = hut ? 8.2f : metal ? 11.8f : barn ? 10.9f : 15.f;
  const float h = hut ? 3.13f : metal ? 4.7f : barn ? 4.12f : 5.86f;
  const float w = width * .5f, d = depth * .5f;
  const Color wall = hut     ? 0xaaa59bu
                     : metal ? 0xac7058u
                     : barn  ? 0xae8b70u
                             : 0xb8aba0u;
  const Color tile = barn ? (size % 2 ? 0x865044u : 0x665149u) : 0x626967u;
  b.tile(wall, hut ? SurfaceArt::Concrete : SurfaceArt::Brick, 4.8f, 3.2f);
  if (!hut && !metal)
    b.tile(tile, barn ? SurfaceArt::Umber : SurfaceArt::Slate, 3.84f, 4.8f);
  b.box(y * (h * .5f), {width, h, depth}, wall);
  b.box(-y * .34f, {width + .1f, 1.14f, depth + .1f}, concrete);
  if (hut || metal) {
    b.box(y * (h + .12f), {width + .45f, .29f, depth + .47f}, roof);
    chimneys(b, info, w, d, h + .27f);
  } else
    pitched_roof(b, w, d, h, barn ? 3.62f : 1.35f, wall, tile);
  for (float side : {-1.f, 1.f}) {
    const auto n = z * side;
    if (hut) {
      facade(b, n, d, width, 1, int(width / 3.4f), true);
      continue;
    }
    const int panels = std::max(2, int(width / 4.7f));
    const float step = width / static_cast<float>(panels);
    for (int i = 0; i < panels; ++i) {
      const auto foot = x * ((static_cast<float>(i) + .5f) * step - w) + n * d;
      b.panel(foot + n * .022f - x * (step * .5f - .084f) + y * (h * .5f),
              x * .084f, y * (h * .5f), n, barn ? timber : trim);
      if (i == panels / 2 || (!barn && i == 0)) {
        const float height = barn ? 1.72f : 1.94f;
        const auto door = foot + y * height;
        b.panel(door + n * .042f, x * 1.93f, y * height, n,
                barn ? timber : steel);
        if (barn) {
          b.panel(door + n * .064f, x * .05f, y * height, n, roof);
          for (float edge : {-1.f, 1.f})
            b.panel(door + n * .082f + x * (edge * .96f), x * .051f,
                    y * height + x * (edge * .92f), n, roof);
        } else
          for (int j = -3; j <= 3; ++j)
            b.panel(door + n * .064f + y * (.51f * static_cast<float>(j)),
                    x * 1.9f, y * .019f, n, iron);
      } else {
        b.panel(foot + y * (h - .98f) + n * .042f, x * 1.74f, y * .59f, n,
                trim);
        b.panel(foot + y * (h - .98f) + n * .062f, x * 1.64f, y * .51f, n,
                dim_window);
        for (float t : {-1.f, 0.f, 1.f})
          b.panel(foot + x * (t * .83f) + y * (h - .98f) + n * .082f, x * .029f,
                  y * .52f, n, trim);
      }
    }
  }
}

// Window and dormer proportions are original. The one large face above
// each gable helps distinguish the angle of otherwise similar roof lines.
void attic(Builder &b, float w, float d, float h, float rise, Color tile,
           bool dormers) {
  for (float side : {-1.f, 1.f}) {
    const auto n = side * x;
    const auto p = n * w + y * (h + rise * .38f);
    b.panel(p + n * .022f, z * .62f, y * .49f, n, trim);
    b.panel(p + n * .042f, z * .54f, y * .42f, n, dim_window);
    b.panel(p + n * .062f, z * .027f, y * .45f, n, trim);
    if (!dormers || rise < 2.2f)
      continue;
    const auto c = x * (w * side * .49f) - z * (d * .63f);
    const auto bottom = c + y * (h + rise * .34f),
               top = c + y * (h + rise * .79f);
    const auto half = x * 1.02f;
    b.quad(bottom - half, bottom + half, top + half, top - half, -z, trim);
    for (float edge : {-1.f, 1.f})
      b.polygon(bottom + half * edge, top + half * edge,
                top + half * edge + z * (d * .52f), x * edge, trim);
    b.panel(top + z * (d * .25f) + y * .01f, x * 1.13f, z * (d * .28f), y,
            tile);
    b.panel((bottom + top) * .5f - z * .02f, x * .88f, y * (rise * .164f), -z,
            glass);
    b.panel((bottom + top) * .5f - z * .04f, x * .031f, y * (rise * .17f), -z,
            trim);
  }
}

// Row buildings continue along the declared attachment axis. Leave narrow
// seams between modules and finish only the exposed sides with windows.
void row_building(Builder &b, const ModelInfo &info, Color wall, bool workshop,
                  bool older) {
  const auto span = info.module_spacing;
  const bool across = span.x > span.z;
  const auto normal = across ? z : x;
  const auto tangent = across ? x : z;
  const float pitch = across ? span.x : span.z;
  const float length = (pitch >= 7 && pitch < 50 ? pitch : 15.f) - .07f;
  const float depth = workshop ? 13.8f : older ? 10.8f : 9.9f;
  const auto extent = tangent * length + normal * depth;
  const int levels = workshop                 ? 1
                     : older                  ? 4
                     : !info.emitters.empty() ? 7
                                              : 3 + int(b.variation % 2);
  const float h = workshop ? 5.25f : static_cast<float>(levels) * 2.85f + .45f;
  const auto color = workshop ? 0xa87359u : wall;
  b.tile(color, workshop ? SurfaceArt::Brick : SurfaceArt::Plaster, 4.8f, 3.2f);
  b.box(y * (h * .5f), extent + y * h, color);
  b.box(y * (-.405f), extent + normal * .07f + y * 1.39f, concrete);
  b.box(y * (h + .12f), extent + normal * .34f + y * .25f, roof);
  b.box(y * (h + .33f), extent + normal * .20f + y * .17f, concrete);
  for (const auto side : {-1.f, 1.f}) {
    const auto n = normal * side;
    const auto outside = n * (depth * .5f);
    if (workshop) {
      b.panel(outside + y * 4.18f + n * .04f, tangent * (length * .47f),
              y * .48f, n, dim_window);
      for (float at = -length * .46f; at < length * .46f; at += 1.28f)
        b.panel(outside + y * 4.18f + n * .05f + tangent * at, tangent * .024f,
                y * .49f, n, steel);
      for (float at = -length * .30f; at < length * .39f; at += 5.f) {
        const auto door = outside + y * 1.74f + n * .07f + tangent * at;
        b.panel(door, tangent * 1.88f, y * 1.74f, n, iron);
        for (int i = -3; i <= 3; ++i)
          b.panel(door + n * .012f + y * (static_cast<float>(i) * .45f),
                  tangent * 1.78f, y * .208f, n, steel);
      }
    } else {
      facade(b, n, depth * .5f, length, levels,
             std::max(3, int(length / 2.75f)), side > 0);
      b.box(outside + y * 2.88f, tangent * length + normal * .26f + y * .16f,
            trim);
      if (older) {
        b.box(outside + y * (h - .31f),
              tangent * length + normal * .31f + y * .18f, trim);
        for (float edge : {-1.f, 1.f})
          b.box(outside + y * (h * .5f) +
                    tangent * (edge * (length * .5f - .18f)),
                tangent * .24f + y * h + normal * .16f, trim);
      } else if (side < 0) {
        for (int i = 1; i < levels; ++i) {
          const auto floor =
              outside + y * (2.85f * static_cast<float>(i) + .18f);
          b.box(floor + n * .46f, tangent * 3.95f + normal * 1.f + y * .15f,
                concrete);
          b.panel(floor + y * .52f + n * .96f, tangent * 1.95f, y * .43f, n,
                  steel);
        }
      }
    }
  }
  if (!workshop && !chimneys(b, info, extent.x * .5f, extent.z * .5f, h + .42f))
    b.box(tangent * (length * .29f) + y * (h + .88f), {.8f, 1.52f, .78f},
          older ? 0x916450u : concrete);
}

void garages(Builder &b, const ModelInfo &info, bool six) {
  const int count = six ? 6 : 1;
  const float width = info.module_spacing.x > 2 && info.module_spacing.x < 21
                          ? info.module_spacing.x
                          : 3.f * static_cast<float>(count);
  const float pitch = width / static_cast<float>(count);
  b.box({0, 1.06f, 0}, {width - .04f, 2.98f, 5.6f}, concrete);
  b.box({0, 2.58f, 0}, {width - .012f, .18f, 5.88f}, roof);
  for (int i = 0; i < count; ++i) {
    const auto door = Point3{
        pitch * (static_cast<float>(i) + .5f) - width * .5f, 1.12f, 2.82f};
    b.panel(door, x * (pitch * .43f), y * 1.12f, z, iron);
    for (int j = -2; j <= 2; ++j)
      b.panel(door + z * .014f + y * (.422f * static_cast<float>(j)),
              x * (pitch * .4f), y * .202f, z,
              i % 3 == 2 ? 0x7b918eu : 0x9caaa9u);
    b.panel(door + z * .03f - y * .54f, x * .155f, y * .036f, z, iron);
  }
}

void building(Builder &b, const ModelInfo &info, const std::string &stem) {
  constexpr Color plaster[] = {0xe1d7be, 0xceb79b, 0xe9e1ca, 0xc79a7e,
                               0xd4c8b4};
  constexpr Color tiles[] = {0x843b2c, 0x755141, 0x525960};
  const unsigned pick = variant(stem);
  b.variation = pick;
  if (stem == "ddr_memorial")
    return memorial(b, info);
  if (stem == "ddr_chimney") {
    b.box(y * 1.5f, {4.8f, 4.5f, 4.8f}, concrete);
    b.panel(y * 1.29f + z * 2.43f, x * .62f, y * 1.28f, z, iron);
    b.panel(y * 1.85f + z * 2.45f, x * .46f, y * .34f, z, dim_window);
    b.box(y * 2.86f + z * 2.47f, {.48f, .14f, .28f}, diffuser);
    b.post(y * 3.73f, y * 24.1f, 1.64f, 0x945240, 12);
    b.post(y * 24.f, y * 36.1f, 1.29f, 0xa85843, 12);
    for (int i = 0; i < 7; ++i) {
      const float a = 24.f + static_cast<float>(i) * 1.86f;
      b.post(y * a, y * (a + .88f), 1.33f, trim, 12);
    }
    b.post(y * 35.9f, y * 36.25f, 1.53f, iron, 12);
    return;
  }
  if (stem.starts_with("ddr_barn_") || stem.starts_with("ddr_storage_") ||
      stem.starts_with("ddr_concretebarracks") ||
      stem == "ddr_falkensee_schlosserei")
    return depot(b, info, stem);
  if (!info.bounds &&
      (group(info, "row house") || stem.starts_with("bw_workshop"))) {
    row_building(b, info, plaster[pick % std::size(plaster)],
                 stem.starts_with("bw_workshop"),
                 stem.find("rowold") != stem.npos);
    return;
  }
  const bool high = group(info, "high rise"),
             school = group(info, "education") || group(info, "education ddr");
  const bool shop = group(info, "commercial") || group(info, "commercial ddr");
  const bool church = group(info, "church");
  const bool medium = group(info, "residential ddr") && group(info, "medium");
  const bool large = group(info, "residential ddr") && group(info, "large");
  const bool office = stem == "ddr_industrial_01";
  const bool snack = stem == "ddr_imbissbude";
  const bool tower = stem.find("wachturm") != std::string::npos;
  const bool signal = group(info, "east german railway");
  int floors = high               ? 9
               : large            ? 4
               : school || medium ? 3
               : shop || church   ? 1
                                  : 2;
  if (shop && !info.emitters.empty() && info.emitters[0].position.y > 9)
    floors = info.emitters[0].position.y > 13 ? 4 : 3;
  float width = high     ? 21.f
                : school ? 32.f
                : shop   ? 23.f
                         : 9.f + static_cast<float>(pick % 4);
  float depth = high || shop ? 14.f
                : church     ? 17.f
                             : 8.f + .6f * static_cast<float>((pick / 5) % 4);
  float h = church                ? 7.f
            : shop && floors == 1 ? 4.5f
                                  : static_cast<float>(floors) * 2.85f + .28f;
  if (office) {
    width = 12.f;
    depth = 15.4f;
  }
  if (snack) {
    width = 5.9f;
    depth = 4.4f;
    h = 3.02f;
  }
  if (medium || large) {
    width = large ? 16.f : 13.f;
    depth = large ? 12.4f : 10.4f;
  }
  if (group(info, "residential ddr") && !info.emitters.empty()) {
    const float tip = std::abs(info.emitters[0].position.z);
    if (tip <= 11)
      depth = std::max(depth, 2 * (tip + .65f));
  }
  if (info.bounds) {
    const auto span = info.bounds->maximum - info.bounds->minimum;
    if (span.x >= 4 && span.x < 100 && span.z >= 4 && span.z < 100 &&
        span.y >= 3 && span.y < 100) {
      width = span.x;
      depth = span.z;
      h = span.y;
    }
  }
  if (tower) {
    b.box({0, 3.75f, 0}, {2.3f, 7.5f, 2.3f}, concrete);
    b.box({0, 8.3f, 0}, {3.2f, 1.6f, 3.2f}, trim);
    b.box({0, 8.4f, 0}, {3.24f, .85f, 3.24f}, glass);
    b.box({0, 9.18f, 0}, {3.7f, .22f, 3.7f}, roof);
    return;
  }
  if (signal) {
    width = 7.5f;
    depth = 5.2f;
    if (!info.emitters.empty()) {
      floors = 3;
      h = 3 * 2.85f + .28f;
      depth = std::clamp(
          (std::abs(info.emitters.front().position.z) + .72f) * 2, 7.5f, 10.f);
    }
  }
  const auto wall = school ? 0xb07c61u : plaster[pick % std::size(plaster)];
  const auto tile = tiles[(pick / 7) % std::size(tiles)];
  const float w = width / 2, d = depth / 2;
  b.tile(wall, school || office ? SurfaceArt::Brick : SurfaceArt::Plaster, 4.8f,
         3.2f);
  b.box({0, h / 2, 0}, {width, h, depth}, wall);
  // The local origin is often on a raised pavement. Extend the foundation
  // below it so the uphill and downhill corners meet sloping terrain.
  b.box({0, -.41f, 0}, {width + .05f, 1.38f, depth + .05f}, concrete);
  for (float side : {-1.f, 1.f}) {
    facade(b, side * z, d, width, floors, std::max(2, int(width / 2.8f)),
           side < 0);
    facade(b, side * x, w, depth, floors, std::max(2, int(depth / 3.4f)),
           false);
  }
  if (high || school || shop || office) {
    b.box({0, h + .15f, 0}, {width + .48f, .34f, depth + .48f}, roof);
    if (!snack)
      b.box({-w * .45f, h + .78f, .8f}, {3.5f, 1.2f, 2.1f}, concrete);
    if (shop)
      b.box({0, snack ? 2.76f : 3.49f, -d - .05f},
            {width, snack ? .36f : .85f, .15f}, blue);
    chimneys(b, info, w, d, h + .32f);
  } else {
    float rise = church ? 4.2f : stem.starts_with("haus03") ? 2.94f : 2.45f;
    // For residential variants a low outlet constrains the maximum
    // height of the ridge. A 0.52 m minimum clearance keeps it visible.
    if (!church && !info.emitters.empty()) {
      const auto p = info.emitters.front().position;
      const float k = 1 - std::abs(p.z) / (d + .27f);
      if (p.y > h && k > .08f)
        rise = std::clamp((p.y - h - .52f) / k, 1.05f, rise);
    }
    b.tile(tile,
           tile == tiles[0]   ? SurfaceArt::Roof
           : tile == tiles[1] ? SurfaceArt::Umber
                              : SurfaceArt::Slate,
           3.84f, 4.8f);
    pitched_roof(b, w, d, h, rise, wall, tile);
    for (const float side : {-1.f, 1.f}) {
      const auto at = Point3{side * (w - .17f), 0, side * (d + .052f)};
      b.post(at + y * .21f, at + y * (h - .24f), .057f, steel);
      b.post(at + y * (h - .24f), at + y * (h - .13f) + z * (side * .19f),
             .057f, steel);
    }
    if (church) {
      b.box({0, 6.8f, -d}, {4.8f, 13.6f, 4.8f}, wall);
      const Point3 c{0, 13.6f, -d}, tip = c + y * 7.5f;
      for (auto n : {x, z, -x, -z}) {
        const auto edge = c + n * 2.65f, u = cross(y, n) * 2.65f;
        b.polygon(edge - u, edge + u, tip, n, roof);
        b.panel(c + n * 2.44f - y * 1.7f, normalized(u) * .6f, y * .95f, n,
                shade);
      }
    } else {
      if (rise >= 1.57f)
        attic(b, w, d, h, rise, tile, stem.starts_with("haus02"));
      if (!chimneys(b, info, w, d, h, rise)) {
        b.box({w * .54f, h + 2.3f, .84f}, {.76f, 2.2f, .69f}, 0x936854);
        b.box({w * .54f, h + 3.42f, .84f}, {.87f, .13f, .77f}, roof);
      }
    }
  }
}

void street_lamp(Builder &b, const ModelInfo &info, const std::string &stem) {
  std::vector<Point3> emitters;
  for (auto point : info.light_positions) {
    if (point.y < 2 || point.y > 18 || std::abs(point.x) > 8 ||
        std::abs(point.z) > 8)
      continue;
    if (std::none_of(emitters.begin(), emitters.end(),
                     [&](Point3 p) { return length(point - p) < .3f; }))
      emitters.push_back(point);
    if (emitters.size() == 4)
      break;
  }
  if (emitters.empty())
    emitters.push_back({-1.3f, 5.4f, 0});
  const float height = emitters.front().y;
  const Color pole = stem.find("wood") != std::string::npos ? timber : steel;
  b.post({}, y * (height - .3f), .089f, pole);
  b.post(-y * .32f, y * .65f, .13f, iron);
  for (const auto p : emitters) {
    const auto elbow =
        y * (height - .52f) + Point3{p.x * .27f, .53f, p.z * .27f};
    b.post(y * (height - .6f), elbow, .069f, pole);
    b.post(elbow, p + y * .15f, .059f, pole);
    b.box(p + y * .13f, {.74f, .19f, .38f}, iron);
    b.box(p, {.67f, .12f, .31f}, diffuser);
  }
}

void beam(Builder &b, const std::string &stem) {
  const bool attached = stem.starts_with("attach");
  const bool pole = stem == "single_pole";
  const float height = pole ? 3.48f : 5.55f;
  const float extension = stem.starts_with("gibbet") ? -4.9f : -4.1f;
  if (!attached) {
    b.post({}, y * (height - .17f), .085f, steel);
    b.post(-y * .32f, y * .58f, .12f, iron);
  }
  if (!pole) {
    const auto elbow = Point3{-.48f, height, 0};
    b.post(y * (height - .35f), elbow, .077f, steel);
    b.post(elbow, {extension, height, 0}, .067f, steel);
    b.post({extension, height, 0}, {extension, height - .48f, 0}, .047f, steel);
  }
}

void traffic_light(Builder &b, bool pedestrian, bool backing) {
  constexpr Color lens[] = {0x631e1a, 0x654913, 0x184b2d};
  b.material(lens[0], "signal_red");
  b.material(lens[1], "signal_amber");
  b.material(lens[2], "signal_green");
  const float h = pedestrian ? .58f : .88f;
  if (backing) {
    b.box({0, 0, .14f}, {.58f, 1.2f, .05f}, trim);
    b.box({0, 0, .10f}, {.51f, 1.12f, .04f}, iron);
  }
  b.box({}, {.31f, h, .22f}, 0x202426);
  b.box({0, 0, .18f}, {.1f, .13f, .18f}, steel);
  for (int i = 0; i < 3; ++i) {
    if (pedestrian && i == 1)
      continue;
    const Point3 center{
        0, static_cast<float>(1 - i) * (pedestrian ? .133f : .265f), -.115f};
    b.disk(center, .112f, 0x151a1c);
    b.disk(center - z * .007f, .098f, lens[i]);
    b.box(center + Point3{0, .116f, -.061f}, {.24f, .022f, .13f}, 0x202426);
  }
  // The local +Z ray is the configured emission direction. A backing
  // collar reaches the support centred roughly 0.45 m behind the origin.
  b.face_forward(-.22f);
}

void digit(Builder &b, Point3 center, unsigned value) {
  // Clockwise segments, starting at the top, then the centre. Viewed from
  // local +Z, screen right is local -X.
  constexpr unsigned segments[] = {63, 6, 91, 79, 102, 109, 125, 7, 127, 111};
  const auto mask = segments[value];
  const auto bar = [&](int i, float dx, float dy, bool horizontal) {
    if ((mask & (1u << i)) == 0)
      return;
    b.panel(center - x * dx + y * dy, x * (horizontal ? .060f : .013f),
            y * (horizontal ? .013f : .043f), -z, iron);
  };
  bar(0, 0, .093f, true);
  bar(1, .048f, .046f, false);
  bar(2, .048f, -.046f, false);
  bar(3, 0, -.093f, true);
  bar(4, -.048f, -.046f, false);
  bar(5, -.048f, .046f, false);
  bar(6, 0, 0, true);
}

void arrow(Builder &b, Point3 center, Point3 direction, Color color) {
  const auto to = normalized(direction);
  const auto up = cross(z, to);
  const auto head = center + direction * .24f;
  b.panel(center - direction * .38f, direction * .62f,
          up * (length(direction) * .17f), -z, color);
  b.polygon(center + direction, head + up * (length(direction) * .53f),
            head - up * (length(direction) * .53f), -z, color);
}

void stop_octagon(Builder &b, Point3 face) {
  for (int layer = 0; layer < 2; ++layer) {
    const auto center = face - z * (.009f * static_cast<float>(layer));
    const float radius = layer ? .357f : .392f;
    const auto edge = [&](int i) {
      const float a = turn * (static_cast<float>(i) + .5f) / 8;
      return center + x * (radius * std::cos(a)) + y * (radius * std::sin(a));
    };
    for (int i = 0; i < 8; ++i)
      b.polygon(center, edge(i), edge(i + 1), -z, layer ? red : white);
  }
  // Positive local X is the driver's left when facing the front panel.
  const auto glyph = [&](float dx, unsigned mask) {
    const auto center = face + x * dx - z * .018f;
    for (int i = 0; i < 3; ++i)
      if (mask & (1u << i))
        b.panel(center + y * (.099f * static_cast<float>(1 - i)), x * .057f,
                y * .014f, -z, white);
    for (int i = 0; i < 4; ++i)
      if (mask & (8u << i))
        b.panel(center + x * (i % 2 ? -.045f : .045f) +
                    y * (i < 2 ? .049f : -.049f),
                x * .012f, y * .049f, -z, white);
  };
  glyph(.2115f, 1 + 2 + 4 + 8 + 64); // S
  glyph(.0705f, 1);                  // T
  b.panel(face + x * .0705f - z * .018f, x * .014f, y * .112f, -z, white);
  glyph(-.0705f, 1 + 4 + 8 + 16 + 32 + 64);
  glyph(-.2115f, 1 + 2 + 8 + 16 + 32);
}

void warning_symbol(Builder &b, Point3 p, const std::string &stem) {
  const auto stroke = [&](Point3 a, Point3 c, float width) {
    b.panel(p + (a + c) * .5f, (c - a) * .5f,
            normalized(cross(c - a, z)) * width, -z, iron);
  };
  if (stem.find("bue_besch") != stem.npos) {
    for (int i = -2; i <= 2; ++i) {
      const auto at = x * (.073f * static_cast<float>(i));
      stroke(at - y * .14f, at + y * .048f, .014f);
    }
    for (float h : {-.098f, -.024f})
      stroke(-x * .18f + y * h, x * .18f + y * h, .014f);
  } else if (stem.find("vereng_r") != stem.npos) {
    stroke({.079f, -.149f, 0}, {.079f, .139f, 0}, .016f);
    stroke({-.112f, -.149f, 0}, {-.112f, -.039f, 0}, .016f);
    stroke({-.112f, -.041f, 0}, {-.035f, .061f, 0}, .016f);
    stroke({-.035f, .057f, 0}, {-.035f, .139f, 0}, .016f);
  } else {
    stroke({0, -.149f, 0}, {0, .126f, 0}, .032f);
    stroke({-.148f, -.035f, 0}, {.148f, -.035f, 0}, .011f);
    b.polygon(p + y * .229f, p + y * .086f - x * .078f,
              p + y * .086f + x * .078f, -z, iron);
  }
}

void priority_bend(Builder &b, Point3 face, bool left, bool yield) {
  const auto c = face - y * (yield ? .785f : .631f);
  const auto d = left ? x : -x;
  b.panel(c, x * .245f, y * .245f, -z, iron);
  b.panel(c - z * .008f, x * .226f, y * .226f, -z, white);
  const auto p = c - z * .016f;
  b.panel(p, x * .184f, y * (yield ? .031f : .012f), -z, iron);
  b.panel(p, x * .012f, y * .184f, -z, iron);
  if (!yield) {
    b.panel(p - y * .086f, x * .031f, y * .099f, -z, iron);
    b.panel(p + d * .086f, x * .099f, y * .031f, -z, iron);
  }
}

void sign(Builder &b, const std::string &stem) {
  const bool mast =
      stem.find("_mast") != stem.npos || stem.starts_with("ddr_zeichen_");
  const bool passing = stem.find("vorbei") != stem.npos;
  const auto center = y * (passing ? 1.05f : mast ? 2.57f : 3.10f);
  if (mast)
    b.post(-y * .25f, center, .038f, steel);
  const auto face = center - z * .11f;
  b.box(center - z * .042f, {.13f, .16f, .13f}, steel);
  const bool yield = stem.find("vorfahrtgew") != stem.npos;
  const bool priority =
      stem.starts_with("vz_att_vorfahrt_") || stem == "ddr_zeichen_vorfahrt";
  const bool rail = stem.starts_with("vz_att_bue_besch");
  const bool narrow = stem.starts_with("vz_att_vereng_r");
  const auto digits = stem.starts_with("ddr_zeichen_geschw")
                          ? std::string_view("geschw")
                          : std::string_view("tempo");
  if (stem == "ddr_zeichen_stop")
    stop_octagon(b, face);
  else if (yield) {
    for (float scale : {1.f, .73f}) {
      const auto p = face - z * (scale < 1 ? .012f : 0.f);
      const auto a = p + Point3{-.44f, .25f, 0} * scale;
      const auto c = p + Point3{.44f, .25f, 0} * scale;
      b.polygon(a, c, p - y * (.51f * scale), -z, scale < 1 ? white : red);
    }
  } else if (stem.find("vorfahrtstr") != std::string::npos) {
    const auto u = (x + y) * .176f, v = (x - y) * .176f;
    b.panel(face, u, v, -z, white);
    b.panel(face - z * .009f, u * .78f, v * .78f, -z, iron);
    b.panel(face - z * .016f, u * .71f, v * .71f, -z, yellow);
  } else if (const auto speed = stem.find(digits); speed != stem.npos) {
    const auto begin = speed + digits.size();
    if (begin + 2 > stem.size())
      return;
    const unsigned a = static_cast<unsigned>(stem[begin] - '0');
    const unsigned c = static_cast<unsigned>(stem[begin + 1] - '0');
    if (a > 9 || c > 9)
      return;
    b.disk(face, .33f, red, 24);
    b.disk(face - z * .009f, .255f, white, 24);
    digit(b, face + x * .08f - z * .017f, a);
    digit(b, face - x * .08f - z * .017f, c);
  } else if (passing) {
    b.disk(face, .32f, white, 24);
    b.disk(face - z * .009f, .296f, blue, 24);
    const auto side = stem.find("vorbei_r") != stem.npos ? -x : x;
    arrow(b, face - z * .016f, (side - y) * .149f, white);
  } else if (stem.starts_with("vz_vs_dir_s")) {
    b.disk(face, .32f, white, 24);
    b.disk(face - z * .009f, .296f, blue, 24);
    const auto side = stem.starts_with("vz_vs_dir_sr") ? -x : x;
    const auto joint = face - y * .034f - z * .017f;
    b.panel(joint - y * .04f, x * .032f, y * .115f, -z, white);
    arrow(b, joint + y * .091f, y * .159f, white);
    if (stem.starts_with("vz_vs_dir_sr") || stem.starts_with("vz_vs_dir_sl"))
      arrow(b, joint + side * .079f, side * .155f, white);
  } else if (stem.find("fahrzeuge") != stem.npos) {
    b.disk(face, .33f, red, 24);
    b.disk(face - z * .009f, .245f, white, 24);
  } else if (stem.find("einfahrt") != stem.npos) {
    b.disk(face, .32f, red, 24);
    b.panel(face - z * .012f, x * .243f, y * .047f, -z, white);
  } else if (stem.find("halte") != stem.npos ||
             stem.find("vb_park") != stem.npos) {
    const float r = stem.find("_s_") != stem.npos ? .235f : .325f;
    b.disk(face, r, red, 24);
    b.disk(face - z * .009f, r * .83f, blue, 24);
    const auto band = [&](Point3 a, Point3 u) {
      b.panel(face - z * .016f, a * (r * .63f), u * (r * .067f), -z, red);
    };
    band(x + y, x - y);
    if (stem.find("halte") != stem.npos)
      band(x - y, x + y);
    if (stem.find("begin") != stem.npos || stem.find("mid") != stem.npos)
      arrow(b, face - z * .022f + y * (r * .46f), x * (r * .31f), white);
    if (stem.find("end") != stem.npos || stem.find("mid") != stem.npos)
      arrow(b, face - z * .022f - y * (r * .46f), -x * (r * .31f), white);
  } else if (priority || rail || narrow || stem.find("kinder") != stem.npos ||
             stem.find("baustelle") != stem.npos) {
    for (float scale : {1.f, .73f}) {
      const auto p = face - z * (scale < 1 ? .009f : 0.f);
      b.polygon(p + Point3{-.44f, -.25f, 0} * scale,
                p + Point3{.44f, -.25f, 0} * scale, p + y * (.51f * scale), -z,
                scale < 1 ? white : red);
    }
    if (priority || rail || narrow)
      warning_symbol(b, face - z * .017f, stem);
    else if (stem.find("baustelle") != stem.npos) {
      const auto origin = face - z * .017f;
      const auto bar = [&](Point3 a, Point3 c, float width) {
        b.panel(origin + (a + c) * .5f, (c - a) * .5f,
                normalized(cross(c - a, z)) * width, -z, iron);
      };
      b.disk(origin + Point3{-.056f, .109f, 0}, .036f, iron, 12);
      bar({-.04f, .075f, 0}, {.066f, -.007f, 0}, .037f);
      bar({-.032f, .049f, 0}, {-.077f, -.006f, 0}, .015f);
      bar({.064f, 0, 0}, {.151f, -.144f, 0}, .021f);
      bar({.064f, 0, 0}, {.004f, -.067f, 0}, .021f);
      bar({.004f, -.067f, 0}, {.02f, -.146f, 0}, .02f);
      bar({.11f, .078f, 0}, {-.145f, -.09f, 0}, .009f);
      b.polygon(origin + Point3{-.237f, -.157f, 0},
                origin + Point3{-.147f, -.069f, 0},
                origin + Point3{-.058f, -.157f, 0}, -z, iron);
    } else
      for (float side : {-1.f, 1.f}) {
        const auto origin = face + x * (side * .076f) - y * .02f - z * .017f;
        const float scale = side > 0 ? .66f : 1.f;
        b.disk(origin + y * (.143f * scale), .031f * scale, iron);
        b.panel(origin + y * (.046f * scale), x * (.029f * scale),
                y * (.058f * scale), -z, iron);
        b.panel(origin + y * (.069f * scale), x * .085f, y * (.012f * scale),
                -z, iron);
        for (float leg : {-1.f, 1.f}) {
          const auto to = Point3{leg * .055f, -.107f, 0} * scale;
          b.panel(origin + to * .5f, to * .55f,
                  normalized(cross(to, z)) * .012f, -z, iron);
        }
      }
  } else {
    b.panel(face, x * .32f, y * .32f, -z, white);
    b.panel(face - z * .01f, x * .296f, y * .296f, -z, blue);
    b.panel(face - y * .05f - z * .02f, x * .043f, y * .16f, -z, white);
    b.panel(face + y * .15f - z * .02f, x * .15f, y * .05f, -z, red);
  }
  if (stem.ends_with("_abknl45") || stem.ends_with("_abknr45"))
    priority_bend(b, face, stem.ends_with("_abknl45"), yield);
  b.face_forward();
  for (auto &m : b.mesh->materials)
    m.double_sided = true;
}

void bench(Builder &b) {
  for (float side : {-1.f, 1.f}) {
    b.box({side * .68f, .23f, 0}, {.11f, .46f, .49f}, concrete);
    b.box({side * .68f, .66f, .22f}, {.06f, .57f, .06f}, iron);
  }
  for (int i = 0; i < 4; ++i)
    b.box({0, .47f, -.195f + .132f * static_cast<float>(i)},
          {1.88f, .05f, .115f}, timber);
  for (int i = 0; i < 3; ++i)
    b.box({0, .64f + .13f * static_cast<float>(i), .18f}, {1.88f, .112f, .055f},
          timber);
}

// The local construction sites place each foot, pole, plank and beacon
// separately. Keep the origins independent to avoid duplicate supports.
void barrier(Builder &b, const std::string &stem) {
  constexpr Color rubber = 0x323336, orange = 0xe79f21;
  if (stem == "rw_barrier_ft") {
    b.box({0, .051f, 0}, {.68f, .17f, .30f}, rubber);
    b.box({0, .14f, 0}, {.36f, .053f, .255f}, iron);
    for (float side : {-1.f, 1.f})
      b.box({side * .253f, .144f, 0}, {.032f, .022f, .24f}, steel);
  } else if (stem == "rw_barrier_pole_1m" || stem == "rw_barrier_pole_2m") {
    const float height = stem.ends_with("2m") ? 2.f : 1.f;
    b.box(y * (height * .5f), {.071f, height, .071f}, steel);
    b.box(y * (height - .018f), {.077f, .036f, .077f}, iron);
    b.box(y * .332f, {.074f, .147f, .074f}, white);
    b.box(y * .49f, {.074f, .169f, .074f}, red);
  } else if (stem == "rw_barrier_1") {
    // The two sets of posts in the local maps are spaced about 2.50 m
    // apart. Lamps have their own origin at the top of the upper rail.
    for (const auto &[h, half] :
         {std::pair{.774f, .124f}, std::pair{.244f, .049f}}) {
      b.box(y * h, {2.50f, half * 2, .06f}, white);
      for (const auto n : {z, -z}) {
        const auto along = cross(n, y);
        for (int i = -2; i <= 2; ++i) {
          auto u = along * .109f,
               v = y * (half - .006f) + along * (half * .67f);
          b.panel(y * h + n * .032f + along * (static_cast<float>(i) * .505f),
                  u, v, n, red);
        }
      }
    }
    for (float side : {-1.f, 1.f})
      b.box({side * 1.195f, .53f, 0}, {.032f, .62f, .048f}, steel);
  } else if (stem == "rw_barrier_light_r" || stem == "rw_barrier_light_y") {
    const auto lens = stem.ends_with("_r") ? 0xd63314u : 0xf8c124u;
    b.box({0, .062f, 0}, {.098f, .151f, .091f}, orange);
    b.box({0, .009f, 0}, {.12f, .033f, .117f}, iron);
    const auto centre = y * .216f;
    b.post(centre - z * .022f, centre + z * .022f, .117f, iron, 16);
    for (const auto n : {z, -z}) {
      b.post(centre + n * .022f, centre + n * .027f, .099f, lens, 16);
      b.post(centre + n * .027f, centre + n * .029f, .047f,
             stem.ends_with("_r") ? 0xfa6342 : 0xffdc60, 12);
    }
  }
}

void excavation(Builder &b, const std::string &stem) {
  constexpr Color loam = 0x72523d, sand = 0xa4835f, clay = 0x95694a;
  if (stem == "rw_digging") {
    // A narrow surface scar with two broken shoulders. No displacement
    // of the terrain grid or invented collision below the road surface.
    b.box({0, -.026f, 0}, {1.68f, .092f, 5.36f}, 0x433932);
    b.panel(y * .021f, x * .47f, z * 2.55f, y, 0x292421);
    for (float side : {-1.f, 1.f}) {
      const auto n = x * side;
      for (int i = -2; i <= 2; ++i) {
        auto mid = n * .675f + z * (1.015f * float(i));
        const float h = (i % 2 == 0) ? .11f : .075f;
        b.box(mid + y * (h * .5f), {.33f, h, .989f}, i % 2 == 0 ? loam : clay);
        b.box(mid + y * h + z * .196f, {.175f, .058f, .21f}, sand);
      }
    }
    b.post({.28f, .068f, -2.55f}, {.28f, .068f, 2.55f}, .055f, timber);
    return;
  }
  const bool large = stem == "rw_heap_2";
  const Point3 top{-.117f, large ? 1.28f : .87f, .093f};
  const auto ring = [large](int i) {
    const float angle = turn * float(i % 11) / 11;
    const float scale = large ? 1.32f : 1.f;
    const Point3 radius{std::cos(angle) * scale, 0, std::sin(angle) * scale};
    const float skew = (i % 11) % 2 == 0 ? .089f : -.052f;
    const auto base =
        radius * (1.21f + skew) + z * (radius.z * .42f) - y * .135f;
    const auto crest = radius * (.66f - skew) + z * (radius.z * .184f) +
                       y * (scale * (.59f + skew));
    return std::pair{base, crest};
  };
  auto [foot, edge] = ring(0);
  for (int i = 1; i <= 11; ++i) {
    const auto [next, brow] = ring(i);
    const auto normal = foot + next + y;
    b.polygon(foot, next, brow, normal, i % 3 ? loam : clay);
    b.polygon(foot, brow, edge, normal, i % 2 ? clay : loam);
    b.polygon(edge, brow, top, y, i % 4 ? clay : sand);
    foot = next;
    edge = brow;
  }
}

void excavator(Builder &b) {
  constexpr Color orange = 0xd28a22, track = 0x343739;
  for (float side : {-1.f, 1.f}) {
    b.box({side * .924f, .31f, 0}, {.505f, .69f, 3.24f}, track);
    const auto n = x * side;
    for (int i = -2; i <= 2; ++i) {
      const auto hub = n * 1.17f + y * .316f + z * (.612f * float(i));
      b.post(hub, hub + n * .025f, .253f, iron, 10);
      b.post(hub + n * .026f, hub + n * .034f, .094f, steel, 8);
    }
  }
  b.post(y * .545f, y * .827f, .755f, iron, 12);
  b.box({0, 1.29f, -.56f}, {2.29f, 1.04f, 2.48f}, orange);
  b.box({-.55f, 1.16f, .546f}, {1.08f, .77f, 1.28f}, orange);
  b.box({-.55f, 2.126f, .546f}, {1.02f, 1.227f, 1.22f}, glass);
  b.box({-.55f, 2.785f, .546f}, {1.12f, .10f, 1.31f}, iron);
  for (const auto a : {-1.f, 1.f})
    for (const auto c : {-1.f, 1.f})
      b.box({-.55f + .505f * a, 2.13f, .546f + .605f * c},
            {.058f, 1.24f, .059f}, iron);
  const Point3 pin{.393f, 1.413f, .308f}, knee{.393f, 3.48f, 2.35f},
      tip{.393f, .48f, 3.51f};
  b.post(pin, knee, .259f, orange, 6);
  b.post(knee, tip, .181f, orange, 6);
  for (const auto &joint : {pin, knee, tip})
    b.post(joint - x * .274f, joint + x * .274f, .166f, iron, 8);
  b.post(pin + z * .66f, knee - y * .079f, .063f, steel);
  b.post(knee + z * .27f, tip + y * .624f, .062f, steel);
  b.box(tip - z * .23f - y * .136f, {1.05f, .624f, .668f}, iron);
  b.box(tip - z * .704f - y * .387f, {1.05f, .124f, .73f}, steel);
}

void telephone_booth(Builder &b) {
  b.box({0, .02f, 0}, {1.03f, .24f, 1.03f}, concrete);
  for (float a : {-1.f, 1.f}) {
    for (float c : {-1.f, 1.f})
      b.box({.48f * a, 1.11f, .48f * c}, {.074f, 2.22f, .074f}, yellow);
    for (auto n : {x * a, z * a}) {
      const auto width = cross(n, y);
      b.panel(n * .48f + y * 1.2f, width * .45f, y * .77f, n, dim_window);
      b.panel(n * .49f + y * .30f, width * .45f, y * .16f, n, yellow);
      b.panel(n * .49f + y * 1.14f, width * .465f, y * .032f, n, yellow);
    }
  }
  b.box({0, 2.12f, 0}, {1.12f, .30f, 1.12f}, yellow);
  b.box({0, 1.22f, .50f}, {.046f, 1.66f, .044f}, yellow);
  b.panel({0, 2.11f, .561f}, x * .34f, y * .088f, z, diffuser);
  b.box({.083f, 1.18f, .54f}, {.035f, .294f, .034f}, iron);
  b.box({0, 2.30f, 0}, {.96f, .11f, .96f}, yellow);
}

void stop_marker(Builder &b, const std::string &stem) {
  constexpr Color green = 0x226a42;
  const bool column = stem == "busstop_column";
  if (column) {
    b.box(y * 1.215f, {.579f, 2.69f, .35f}, green);
    b.box(y * 2.434f, {.713f, .64f, .383f}, green);
    b.box(y * .247f, {.642f, .542f, .381f}, iron);
    for (auto n : {z, -z}) {
      const auto right = cross(n, y);
      b.panel(n * .177f + y * 1.791f, right * .277f, y * .279f, n, trim);
      b.panel(n * .18f + y * 1.791f, right * .262f, y * .262f, n, stop_label);
    }
  } else {
    b.post(-y * .28f, y * 2.65f, .048f, steel);
    if (stem == "busstop_old_temp") {
      b.box(y * .067f, {.61f, .189f, .39f}, iron);
      b.box(y * .697f, {.079f, .185f, .079f}, red);
    }
  }
  const auto h = column ? 2.436f : 2.56f;
  const auto depth = column ? .21f : .052f;
  b.post({0, h, -depth}, {0, h, depth}, .317f, green, 24);
  for (auto n : {z, -z}) {
    const auto width = cross(n, y);
    b.post(y * h + n * depth, y * h + n * (depth + .008f), .271f, yellow, 24);
    const auto p = y * h + n * (depth + .01f);
    for (float side : {-1.f, 1.f})
      b.panel(p + side * .105f * width, width * .031f, y * .162f, n, green);
    b.panel(p, width * .09f, y * .032f, n, green);
  }
}

void timetable(Builder &b, const std::string &stem) {
  const int columns = stem.starts_with("timetablepole2x") ? 2 : 1;
  const int rows = columns == 1 ? 1 : stem.ends_with("x3") ? 3 : 2;
  if (columns > 1)
    for (float side : {-1.f, 1.f})
      b.post({side * .389f, -.15f, 0}, {side * .389f, 2.2f, 0}, .036f, steel);
  for (int i = 0; i < columns; ++i)
    for (int j = 0; j < rows; ++j) {
      auto p =
          Point3{.222f * (2 * float(i) - float(columns - 1)), 1.56f, .104f};
      if (rows > 1)
        p.y = 1.93f - float(j) * .535f;
      const float h = rows > 1 ? .26f : .314f;
      b.box(p, {.43f, 2 * h, .086f}, iron);
      b.panel(p + z * .046f, x * .192f, y * (h - .022f), z, trim);
      b.panel(p + z * .049f + y * (h - .084f), x * .173f, y * .043f, z, blue);
      for (int line = 0; line < 8; ++line) {
        const float row = h * .43f - static_cast<float>(line) * .166f * h;
        b.panel(p + z * .049f + y * row, x * .166f, y * .008f, z,
                line % 3 ? steel : iron);
      }
    }
}

void shelter(Builder &b) {
  for (float side : {-1.f, 1.f}) {
    for (float depth : {-1.f, 1.f})
      b.box({side * 1.682f, 1.08f, depth * .724f}, {.069f, 2.59f, .063f},
            steel);
    b.box({side * 1.682f, .507f, 0}, {.064f, .82f, 1.413f}, concrete);
    b.box({side * 1.682f, 1.521f, -.33f}, {.035f, 1.191f, .76f}, glass);
    b.box({side * 1.682f, 1.529f, .059f}, {.045f, 1.241f, .039f}, steel);
  }
  b.box({0, 1.108f, -.744f}, {3.37f, 2.214f, .071f}, concrete);
  b.box({0, 2.317f, 0}, {3.714f, .208f, 1.838f}, trim);
  b.box({0, 2.44f, 0}, {3.79f, .07f, 1.906f}, iron);
  for (float side : {-1.f, 1.f})
    b.box({side * .986f, .16f, -.328f}, {.125f, .578f, .332f}, iron);
  for (int i = 0; i < 4; ++i)
    b.box({0, .463f, -.541f + float(i) * .129f}, {2.77f, .069f, .111f}, timber);
  for (int i = 0; i < 3; ++i)
    b.box({0, .646f + float(i) * .132f, -.624f}, {2.77f, .11f, .045f}, timber);
}

void street_furniture(Builder &b, const std::string &stem) {
  if (stem == "misc_subwaysign") {
    b.post(-y * .25f, y * 3.24f, .061f, steel);
    const auto center = y * 3.08f;
    b.box(center, {.95f, .966f, .178f}, trim);
    for (float s : {-1.f, 1.f}) {
      const auto n = z * s;
      const auto p = center + n * .108f;
      b.panel(center + n * .094f, x * .434f, y * .438f, n, blue);
      for (float side : {-1.f, 1.f})
        b.panel(p + x * (side * .184f) + y * .051f, x * .061f, y * .253f, n,
                diffuser);
      b.panel(p - y * .234f, x * .157f, y * .061f, n, diffuser);
      for (float side : {-1.f, 1.f})
        b.panel(p + x * (side * .164f) - y * .201f, (x * side + y) * .059f,
                (x * side - y) * .043f, n, diffuser);
    }
  } else if (stem == "phonedistbox_1") {
    b.box({0, .064f, 0}, {1.12f, .37f, .39f}, concrete);
    b.box({0, .702f, 0}, {1.06f, 1.f, .33f}, 0x878c80);
    b.box({0, 1.22f, 0}, {1.13f, .062f, .39f}, 0x697065);
    for (float side : {-1.f, 1.f}) {
      b.panel({side * .252f, .70f, .171f}, x * .246f, y * .461f, z, 0x9ba195);
      b.box({side * .059f, .71f, .18f}, {.024f, .084f, .025f}, iron);
    }
  } else if (stem.starts_with("telefonzelle"))
    telephone_booth(b);
  else if (stem.starts_with("muelleinmer")) {
    b.post({0, -.15f, -.18f}, {0, 1.15f, -.18f}, .034f, steel);
    b.post(y * .35f, y * .974f, .194f, 0xe66924, 12);
    b.post(y * .973f, y * .99f, .154f, iron, 12);
    b.box({0, 1.13f, 0}, {.43f, .045f, .42f}, 0xe66924);
  } else if (stem.starts_with("glaskontainer")) {
    const auto color = stem.ends_with("_b")   ? 0x884523u
                       : stem.ends_with("_g") ? 0x346b4au
                                              : trim;
    b.post(-y * .12f, y * 1.25f, .77f, color, 12);
    b.post(y * 1.25f, y * 1.47f, .68f, color, 12);
    b.box(y * 1.52f, {.24f, .14f, .09f}, steel);
    for (auto n : {x, -x, z, -z}) {
      const auto hole = n * .744f + y * 1.025f;
      b.post(hole, hole + n * .052f, .138f, iron, 12);
      b.panel(n * .776f + y * .61f, cross(y, n) * .18f, y * .094f, n, trim);
    }
  } else if (stem.starts_with("timetable_pole") || stem == "timetable" ||
             stem.starts_with("timetablepole2x")) {
    timetable(b, stem);
  } else if (stem == "wartehaus_ddr") {
    shelter(b);
  } else if (stem == "ddr_busstop" || stem == "busstop_old_temp" ||
             stem == "busstop_column" ||
             stem == "ddr_zeichen_haltestellenbereich") {
    stop_marker(b, stem);
  } else if (stem == "stone_01") {
    const Point3 top{-.038f, .51f, .041f};
    const auto base = Point3{0, -.23f, 0};
    auto last = Point3{.43f, .25f, 0};
    for (int i = 1; i <= 7; ++i) {
      const float a = turn * static_cast<float>(i) / 7.f;
      const auto next =
          Point3{std::cos(a) * .43f, i % 2 ? .25f : .16f, std::sin(a) * .38f};
      b.polygon(last, top, next, y, 0x8a8073);
      b.polygon(last, base, next, -y, 0x736b63);
      last = next;
    }
  }
}

void railway_signal(Builder &b, float h) {
  b.post({}, y * h, .108f, steel);
  for (float side : {-1.f, 1.f})
    b.post(x * (.15f * side), {side * .15f, h, 0}, .028f, iron);
  b.box({.57f, h - .31f, -.18f}, {1.48f, .25f, .06f}, red);
  b.box({.63f, h - .31f, -.22f}, {1.1f, .14f, .03f}, white);
  b.disk({1.29f, h - .31f, -.24f}, .22f, red);
  b.disk({1.29f, h - .31f, -.26f}, .13f, white);
}

struct Dial {
  int faces;
  float height, depth, radius;
  Mat4 face(int n) const {
    const float yaw = turn * static_cast<float>(n) / static_cast<float>(faces);
    return Mat4::rotation(y, yaw) * Mat4::translation({0, height, -depth});
  }
};

Dial clock_dial(std::string_view stem) {
  return stem == "uhrenwuerfel" ? Dial{4, 3.33f, .476f, .398f}
                                : Dial{2, 3.08f, .124f, .42f};
}

void clock_case(Builder &b, std::string_view stem) {
  const auto dial = clock_dial(stem);
  b.post(-y * .25f, y * (dial.height - .22f), .075f, steel);
  b.post(-y * .17f, y * .35f, .12f, iron);
  b.box(y * dial.height, {.92f, 1.02f, 2 * dial.depth - .024f}, iron);
  b.box(y * (dial.height + .54f), {.986f, .087f, 2 * dial.depth + .064f},
        steel);
  for (int n = 0; n < dial.faces; ++n) {
    const auto offset = b.mesh->vertices.size();
    b.disk({}, dial.radius, diffuser, 32);
    for (int i = 0; i < 12; ++i) {
      const float angle = turn * static_cast<float>(i) / 12;
      const Point3 radial{std::sin(angle), std::cos(angle), 0};
      const float size = i % 3 == 0 ? .046f : .026f;
      b.panel(radial * (dial.radius - size - .017f) - z * .005f,
              cross(z, radial) * .009f, radial * size, -z, iron);
    }
    const auto pose = dial.face(n);
    for (std::size_t i = offset; i < b.mesh->vertices.size(); ++i) {
      auto &v = b.mesh->vertices[i];
      v.position = pose.point(v.position);
      v.normal = pose.vector(v.normal);
    }
  }
}

std::shared_ptr<const Mesh> clock_hand(bool minute) {
  Builder b;
  const auto reach = minute ? .826f : .537f, half = minute ? .031f : .048f;
  b.panel(y * (reach * .45f), x * half, y * (reach * .55f), -z, 0x1c252b);
  if (minute)
    b.disk(-z * .007f, .062f, red, 12);
  return b.finish();
}

void hay_bale(Builder &b) {
  constexpr Color straw = 0xc6a058, braid = 0xae8247;
  const auto axis = y * .622f;
  b.post(axis - x * .69f, axis + x * .69f, .65f, straw, 16);
  for (float side : {-1.f, 1.f}) {
    const auto out = x * side;
    b.post(axis + out * .39f, axis + out * .417f, .656f, braid, 16);
    b.post(axis + out * .69f, axis + out * .699f, .488f, braid, 16);
    b.post(axis + out * .699f, axis + out * .704f, .427f, straw, 16);
    b.post(axis + out * .704f, axis + out * .709f, .129f, braid, 12);
  }
}

void cattle(Builder &b) {
  // Five animals on a small pasture. Their centres and bearings are
  // independent, with the lowered neck on the grazing animals.
  constexpr Color hide = 0xe5ddc9, patch = 0x393934, nose = 0x956e5c;
  constexpr Point3 origins[] = {{-.8f, 0, .7f},
                                {3.1f, 0, -.8f},
                                {-3.6f, 0, -2.4f},
                                {-2.9f, 0, 3.3f},
                                {2.8f, 0, 2.7f}};
  constexpr float yaw[] = {.7f, 1.72f, -1.25f, -2.3f, .14f};
  for (std::size_t n = 0; n < std::size(origins); ++n) {
    const auto offset = b.mesh->vertices.size();
    const bool grazing = n % 2 == 0;
    const auto head = Point3{0, grazing ? .42f : 1.27f, 1.19f};
    b.post({0, 1.016f, -.821f}, {0, 1.016f, .711f}, .362f, hide, 8);
    b.post({0, 1.016f, -.59f}, {0, 1.016f, -.18f}, .369f, patch, 8);
    b.post({0, 1.016f, .242f}, {0, 1.016f, .455f}, .366f, patch, 8);
    b.post({0, 1.069f, .609f}, head, .222f, patch, 6);
    b.post(head, head + Point3{0, -.209f, .225f}, .184f, hide, 6);
    b.box(head + Point3{0, -.216f, .245f}, {.254f, .179f, .17f}, nose);
    for (float side : {-1.f, 1.f}) {
      b.post(head + x * (.12f * side),
             head + Point3{.321f * side, .051f, .018f}, .063f, patch, 4);
      b.box(head + Point3{.153f * side, -.019f, .098f}, {.033f, .058f, .054f},
            patch);
      for (float along : {-1.f, 1.f}) {
        const Point3 hip{side * .21f, .922f, along * .57f};
        const auto knee = hip - y * .49f - z * (along * .065f);
        const auto foot = Point3{hip.x, .101f, hip.z + side * .029f};
        b.post(hip, knee, .105f, along > 0 ? patch : hide, 5);
        b.post(knee, foot, .057f, hide, 5);
        b.box(foot - y * .059f, {.115f, .11f, .156f}, patch);
      }
    }
    b.post({0, 1.28f, -.795f}, {.088f, .46f, -.93f}, .025f, patch, 4);
    const auto pose = Mat4::translation(origins[n]) * Mat4::rotation(y, yaw[n]);
    for (std::size_t i = offset; i < b.mesh->vertices.size(); ++i) {
      auto &v = b.mesh->vertices[i];
      v.position = pose.point(v.position);
      v.normal = pose.vector(v.normal);
    }
  }
}

} // namespace

std::vector<Instance> standin_attachments(const ModelInfo &info,
                                          float seconds) {
  if (!info.clock_hands || !std::isfinite(seconds))
    return {};
  const auto stem = key(platform::utf8(info.source.stem()));
  if (stem != "werbeuhr" && stem != "uhrenwuerfel")
    return {};
  static const auto minute = clock_hand(true), hour = clock_hand(false);
  const auto dial = clock_dial(stem);
  const auto scale = Mat4::scale({dial.radius, dial.radius, dial.radius});
  std::vector<Instance> out;
  out.reserve(static_cast<std::size_t>(dial.faces) * 2);
  for (int n = 0; n < dial.faces; ++n) {
    const auto face = dial.face(n);
    for (const bool slow : {false, true}) {
      auto &part = out.emplace_back();
      part.mesh = slow ? hour : minute;
      const auto period = slow ? 43200.f : 3600.f;
      const auto angle = -turn * std::fmod(seconds, period) / period;
      part.transform = face * Mat4::translation(-z * (slow ? .016f : .025f)) *
                       Mat4::rotation(z, angle) * scale;
    }
  }
  return out;
}

bool standin_supports_emitters(const Mesh &mesh, const ModelInfo &info) {
  // No public geometry metadata is needed by the renderer. A single
  // horizontal mouth is sufficient for overlapping flame and smoke.
  std::vector<Point3> ports;
  for (const auto &part : mesh.parts) {
    if (mesh.materials.at(part.material).name != "smoke_port")
      continue;
    for (std::size_t i = part.first_index;
         i < part.first_index + part.index_count; i += 3) {
      const auto p = [&](std::size_t j) {
        return mesh.vertices.at(mesh.indices.at(i + j)).position;
      };
      ports.push_back((p(0) + p(1) + p(2)) / 3.f);
    }
  }
  if (ports.empty())
    return false;
  for (const auto &e : info.emitters) {
    if (!e.supported() || e.frequency.mean.constant <= 0)
      continue;
    if (std::none_of(ports.begin(), ports.end(),
                     [&](Point3 p) { return length(e.position - p) < .16f; }))
      return false;
  }
  return true;
}

std::vector<MaterialBinding> standin_bindings(const Mesh &mesh,
                                              int night_mode) {
  std::vector<MaterialBinding> bindings;
  for (std::size_t i = 0; i < mesh.materials.size(); ++i) {
    const auto &name = mesh.materials[i].name;
    Point3 glow;
    if (name == "room")
      glow = {.55f, .36f, .17f};
    else if (name == "curtain")
      glow = {.20f, .18f, .13f};
    else if (name == "lamp")
      glow = {1.4f, 1.27f, .89f};
    else if (name == "stop_label" ||
             (name.starts_with("label_") && name.size() == 7 &&
              name.back() >= '0' && name.back() <= '7')) {
      if (bindings.empty())
        bindings.resize(mesh.materials.size());
      bindings[i].text_index = name == "stop_label" ? 0 : name.back() - '0';
      bindings[i].clamp = true;
      bindings[i].depth_write = false;
      continue;
    } else
      continue;
    if (bindings.empty())
      bindings.resize(mesh.materials.size());
    bindings[i].night_emission = glow;
    bindings[i].night_mode = night_mode;
  }
  return bindings;
}

std::shared_ptr<const Mesh> standin(const ModelInfo &info) {
  if (info.surface || info.editor_only || info.helper_arrow || info.tree ||
      group(info, "crossings"))
    return {};
  const auto stem = key(platform::utf8(info.source.stem()));
  if (!info.groups.empty()) {
    const auto category = key(info.groups.front());
    if (category.starts_with("dbc ") || category == "objekte" ||
        category == "hvv" || category == "gebaeude109" ||
        category == "gebaeude688")
      return detail::street_standin(info, stem);
  }
  Builder b;
  if (stem == "garage_1_single" || stem == "garage_1_sixpack")
    garages(b, info, stem.ends_with("sixpack"));
  else if (group(info, "buildings") && !group(info, "automobile")) {
    building(b, info, stem);
    if (b.palette.contains(concrete))
      b.tile(concrete, SurfaceArt::Concrete, 4.8f, 3.2f);
    b.map_tiles();
  } else if (group(info, "traffic lights"))
    traffic_light(b, stem.find("mensch") != std::string::npos,
                  stem.find("blind") != std::string::npos);
  else if (group(info, "lights")) {
    if (stem.find("beam") != std::string::npos || stem == "single_pole")
      beam(b, stem);
    else
      street_lamp(b, info, stem);
  } else if (group(info, "traffic signs") &&
             (stem.find("vorfahrt") != stem.npos ||
              stem.find("sackg") != stem.npos ||
              stem.starts_with("ddr_zeichen_geschw") ||
              stem == "ddr_zeichen_stop" ||
              stem.starts_with("vz_att_bue_besch") ||
              stem.starts_with("vz_att_vereng_r") ||
              stem.starts_with("vz_vb_tempo") ||
              stem.starts_with("vz_vs_vorbei") ||
              stem.starts_with("vz_vb_halte") ||
              stem.starts_with("vz_vb_park") ||
              stem.starts_with("vz_vb_einfahrt") ||
              stem.starts_with("vz_att_kinder") ||
              stem.starts_with("vz_att_baustelle") ||
              stem.starts_with("vz_vs_dir_s") ||
              stem.starts_with("vz_vb_fahrzeuge")))
    sign(b, stem);
  else if (stem.starts_with("parkbench"))
    bench(b);
  else if (stem.starts_with("bollard")) {
    b.post(-y * .32f, y * .68f, .14f, concrete, 12);
    b.post(y * .50f, y * .61f, .143f, trim, 12);
  } else if (stem.starts_with("formsignal"))
    railway_signal(b, stem.find("6m") != std::string::npos ? 6.f : 10.f);
  else if (group(info, "railroad") || group(info, "east german railway"))
    return detail::railway_standin(info, stem);
  else if (stem.starts_with("rw_barrier_"))
    barrier(b, stem);
  else if (stem == "rw_heap_1" || stem == "rw_heap_2" || stem == "rw_digging")
    excavation(b, stem);
  else if (stem == "bagger" && group(info, "static vehicles"))
    excavator(b);
  else if (stem == "werbeuhr" || stem == "uhrenwuerfel")
    clock_case(b, stem);
  else if (stem == "haybale" && group(info, "agriculture"))
    hay_bale(b);
  else if (stem == "cows" && group(info, "animals"))
    cattle(b);
  else
    street_furniture(b, stem);
  return b.finish();
}

} // namespace openbus::assets
