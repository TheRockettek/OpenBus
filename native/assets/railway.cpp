#include "detail.hpp"
#include "geometry.hpp"

namespace openbus::assets::detail {
namespace {

using geometry::Builder;
using geometry::Color;
using geometry::x;
using geometry::y;
using geometry::z;

constexpr Color iron = 0x373b3b, rail = 0x7e7871, oxidized = 0x79533e,
                concrete = 0xa9a69b;
constexpr Color porcelain = 0xd6d5c6, lattice = 0x626f64, yellow = 0xe6a926,
                black = 0x1e2525;
constexpr Color red = 0xaf3021, white = 0xece9da;

// The local X and Y datums come from the matching track spline profiles.
// The visible support is original scenery and does not affect rail paths.
void conductor(Builder &b, bool narrow, bool left, bool ramp) {
  const float side = left ? -1.f : 1.f;
  const float offset = side * (narrow ? 1.12f : 1.57f);
  const float bottom = narrow ? .498f : .584f;
  const float top = narrow ? .708f : .729f;
  const float r = narrow ? .089f : .071f;
  if (ramp) {
    // Ramp placements usually mark the start of a powered spline.
    // Extend towards the unpowered track, outside the spline itself.
    const auto section = [&](float dx, float height, bool tip) {
      return Point3{offset + dx, height + (tip ? -.12f : 0.f),
                    tip ? -1.52f : 0.f};
    };
    for (float edge : {-r, r}) {
      b.quad(section(edge, bottom, false), section(edge, top, false),
             section(edge, top, true), section(edge, bottom, true), x * edge,
             rail);
    }
    b.quad(section(-r, top, false), section(r, top, false),
           section(r, top, true), section(-r, top, true), y, concrete);
    b.quad(section(-r, bottom, false), section(r, bottom, false),
           section(r, bottom, true), section(-r, bottom, true), -y, iron);
    b.quad(section(-r, top, true), section(r, top, true),
           section(r, bottom, true), section(-r, bottom, true), -z, iron);
    return;
  }
  // Keep repeated supports small. Each one may be instanced every 4.8 m.
  b.box({offset, .204f, 0}, {.32f, .23f, .225f}, concrete);
  b.box({offset, (bottom + .31f) * .5f, 0}, {.118f, bottom - .31f, .12f},
        porcelain);
  b.box({offset, bottom - .018f, 0}, {.225f, .044f, .19f}, iron);
  b.box({offset + side * (r + .015f), (bottom + top) * .5f, 0},
        {.035f, top - bottom, .12f}, iron);
}

using Segment = ModelInfo::RailSegment;
struct Section {
  Point3 center, right;
};

Section section(const Segment &curve, float s) {
  const float delta = curve.radius == 0 ? 0 : s / curve.radius;
  // Chord through the halfway bearing avoids subtracting two nearly
  // equal cosines near the common origin.
  const float chord =
      curve.radius == 0 ? s : 2 * curve.radius * std::sin(delta * .5f);
  const float mid = curve.heading + delta * .5f, end = curve.heading + delta;
  return {curve.start + Point3{std::sin(mid), 0, std::cos(mid)} * chord,
          {std::cos(end), 0, -std::sin(end)}};
}

struct Track {
  std::span<const Segment> segments;
  float length = 0, power_start = 0, conductor = 0;
  Section sample(float t) const {
    float s = std::clamp(t, 0.f, 1.f) * length;
    for (const auto &piece : segments) {
      if (s <= piece.length)
        return section(piece, s);
      s -= piece.length;
    }
    return section(segments.back(), segments.back().length);
  }
  bool valid() {
    if (segments.empty() || segments.size() > 3)
      return false;
    Point3 last{0, segments.front().start.y, 0};
    for (const auto &p : segments) {
      if (!(openbus::length(last - p.start) < .04f && p.start.y > .4f &&
            p.start.y < .5f && std::abs(p.heading) < .2f && p.length > 0 &&
            p.length < 30 &&
            (p.radius == 0 ||
             (std::abs(p.radius) > 180 && std::abs(p.radius) < 200))))
        return false;
      // Some records change the conductor profile halfway through
      // the curve. Maintain the initial offset to avoid a lateral gap.
      if (conductor == 0 && std::abs(p.conductor) > .95f &&
          std::abs(p.conductor) < 1.8f) {
        power_start = length;
        conductor = p.conductor;
      }
      last = section(p, p.length).center;
      length += p.length;
    }
    return length > 26 && length < 28;
  }
};

void rail_strip(Builder &b, Section a, Section c, float offset, float wa,
                float wc, float height, Color top, Color web) {
  const auto p = a.center + a.right * offset, q = c.center + c.right * offset;
  b.quad(p - a.right * wa, p + a.right * wa, q + c.right * wc, q - c.right * wc,
         y, top);
  for (float side : {-1.f, 1.f}) {
    const auto edge = p + a.right * (wa * side),
               end = q + c.right * (wc * side);
    b.quad(edge, end, end - y * height, edge - y * height, a.right * side, web);
  }
}

void power_rail(Builder &b, const Track &track) {
  if (track.conductor == 0)
    return;
  const bool narrow = std::abs(track.conductor) < 1.3f;
  const float width = narrow ? .089f : .071f, h = narrow ? .708f : .729f;
  const float height = narrow ? .210f : .145f;
  const auto first = track.power_start;
  const auto at = [&](float s) {
    auto out = track.sample(s / track.length);
    out.center.y = h - std::max(0.f, 1 - (s - first) / 1.52f) * .12f;
    return out;
  };
  auto last = at(first);
  for (float s = first + 1.52f; s < track.length; s += 1.52f) {
    const auto end = at(s);
    rail_strip(b, last, end, track.conductor, width, width, height, concrete,
               iron);
    last = end;
  }
  rail_strip(b, last, at(track.length), track.conductor, width, width, height,
             concrete, iron);
  for (float s = first + 1.83f; s < track.length; s += 4.8f) {
    const auto point = at(s);
    const auto center = point.center + point.right * track.conductor;
    b.box({center.x, .405f, center.z}, {.15f, .34f, .156f}, porcelain);
    b.box({center.x, h - height, center.z}, {.29f, .066f, .21f}, iron);
  }
}

void turnout(Builder &b, const ModelInfo &info) {
  // The EW190 family declares the through road first. A conductor can
  // split either road into shorter pieces without changing its alignment.
  const auto paths = std::span(info.turnout);
  const auto first = std::find_if(paths.begin(), paths.end(),
                                  [](const auto &p) { return p.radius != 0; });
  if (first == paths.end() || first == paths.begin())
    return;
  const auto n = static_cast<std::size_t>(first - paths.begin());
  Track main{paths.first(n)}, branch{paths.subspan(n)};
  if (!main.valid() || !branch.valid())
    return;
  const float sign = first->radius > 0 ? 1.f : -1.f;
  const auto junction = branch.sample(1).center;
  if (!(std::abs(junction.x - sign * 1.82f) < .08f &&
        std::abs(junction.z - 26.92f) < .08f))
    return;
  constexpr float gauge = .753f;
  constexpr Color gravel = 0x736e66, shoulder = 0x645c54, timber = 0x675044;
  const auto side = [&](float t, float offset, float height) {
    auto road = offset * sign > 0 ? branch.sample(t) : main.sample(t);
    road.center.y = height;
    return road.center + road.right * offset;
  };
  // Single shared ballast bed. Its outer edges and the ends of the
  // sleepers track the widening between the two centre lines.
  for (int i = 0; i < 18; ++i) {
    const float a = static_cast<float>(i) / 18,
                c = static_cast<float>(i + 1) / 18;
    b.quad(side(a, -1.5f, .248f), side(a, 1.5f, .248f), side(c, 1.5f, .248f),
           side(c, -1.5f, .248f), y, gravel);
    for (float s : {-1.f, 1.f})
      b.quad(side(a, 1.5f * s, .248f), side(c, 1.5f * s, .248f),
             side(c, 2.1f * s, 0), side(a, 2.1f * s, 0), y + x * s, shoulder);
  }
  for (int i = 0; i < 45; ++i) {
    const float t = (static_cast<float>(i) + .5f) / 45;
    const auto p = side(t, -1.34f, .3f), q = side(t, 1.34f, .3f);
    const auto reach = normalized(q - p), half = cross(y, reach) * .116f;
    const Color tie = i % 5 == 1 ? 0x755d4eu : timber;
    b.panel((p + q) * .5f, (q - p) * .5f, half, y, tie);
    for (float s : {-1.f, 1.f}) {
      b.panel((p + q) * .5f + half * s - y * .029f, (q - p) * .5f, y * .029f,
              half * s, tie);
      b.panel((s > 0 ? q : p) - y * .029f, half, y * .029f, reach * s, tie);
    }
  }
  for (float side_sign : {-1.f, 1.f}) {
    rail_strip(b, main.sample(0), main.sample(1), gauge * side_sign, .035f,
               .035f, .15f, rail, oxidized);
    // Start the blades where the separation is visibly nonzero.
    // A 2 mm lift keeps the fixed turnout frog above the running head.
    const auto at = [&](float t) {
      auto p = branch.sample(t);
      p.center.y += .002f;
      return p;
    };
    for (int i = 2; i < 18; ++i)
      rail_strip(b, at(static_cast<float>(i) / 18),
                 at(static_cast<float>(i + 1) / 18), side_sign * gauge,
                 i == 2 ? .004f : .035f, .035f, .15f, rail, oxidized);
    const auto &road = side_sign == sign ? branch : main;
    rail_strip(b, road.sample(.773f), road.sample(.971f), side_sign * .625f,
               .031f, .031f, .13f, iron, oxidized);
  }
  power_rail(b, main);
  power_rail(b, branch);
}

void buffer(Builder &b) {
  constexpr float gauge = .75f;
  for (float side : {-1.f, 1.f}) {
    const float at = side * gauge;
    b.box({at, .475f, 0}, {.14f, .10f, 2.35f}, oxidized);
    b.box({at, .974f, -.46f}, {.13f, 1.02f, .13f}, oxidized);
    b.post({at, .48f, .97f}, {at, 1.38f, -.46f}, .104f, iron, 4);
    b.post({side * .865f, 1.437f, -.49f}, {side * .865f, 1.437f, -.74f}, .149f,
           iron, 8);
  }
  b.box({0, 1.44f, -.48f}, {2.54f, .33f, .21f}, oxidized);
  b.box({0, 1.44f, -.593f}, {1.28f, .21f, .028f}, white);
  b.panel({0, 1.44f, -.617f}, x * .588f, y * .072f, -z, red);
  b.box({0, .59f, .735f}, {1.64f, .094f, .08f}, iron);
}

void hangers(Builder &b) {
  // Fahrdraht.sli spans Y=6.38..8.25. No extra catenary wire is drawn.
  b.box({0, 8.28f, 0}, {1.34f, .069f, .072f}, lattice);
  b.post({-.56f, 8.29f, 0}, {0, 6.38f, 0}, .021f, iron, 4);
  b.post({.56f, 8.29f, 0}, {0, 6.38f, 0}, .021f, iron, 4);
  b.post({0, 8.23f, 0}, {0, 8.47f, 0}, .056f, porcelain, 6);
  b.box({0, 6.4f, 0}, {.156f, .07f, .075f}, iron);
}

void mast(Builder &b, bool tower, bool extended) {
  // Free-standing towers use their actual placement. Cantilever poles are
  // generally attached at track centre with the perpendicular side chosen
  // by a half-turn in the map record.
  const float width = tower ? .64f : .365f;
  const float h = tower ? 10.43f : 8.91f;
  const float center = tower ? 0.f : extended ? -5.2f : -3.1f;
  b.box({center, .16f, 0}, {width + .32f, .87f, width + .32f}, concrete);
  for (float side : {-1.f, 1.f}) {
    b.box({center + side * width * .48f, h * .5f, 0}, {.078f, h, width * .73f},
          lattice);
    if (tower)
      b.box({center, h * .5f, side * width * .342f}, {.075f, h, .077f},
            lattice);
  }
  const int cells = tower ? 11 : 14;
  const float step = (h - .48f) / static_cast<float>(cells);
  for (int i = 0; i < cells; ++i) {
    const float offset = (i % 2 ? -.48f : .48f) * width;
    const float start = .48f + step * static_cast<float>(i);
    b.post({center - offset, start, 0}, {center + offset, start + step, 0},
           .041f, lattice, 4);
  }
  b.box({center, h, 0}, {width + .1f, .12f, width + .06f}, iron);
  if (tower) {
    for (float at : {8.29f, 10.19f})
      b.box({0, at, 0}, {1.38f, .118f, .14f}, iron);
  } else {
    b.box({(center + .73f) * .5f, 8.29f, 0}, {.78f - center, .104f, .102f},
          lattice);
    b.post({center, 6.39f, 0}, {-.3f, 8.29f, 0}, .058f, lattice, 6);
    hangers(b);
  }
}

void shunting_marker(Builder &b) {
  b.post(-y * .18f, y * 2.94f, .053f, rail, 6);
  b.box({0, 2.65f, 0}, {.84f, .76f, .088f}, black);
  const Point3 points[] = {{-.34f, 2.96f, -.058f},
                           {-.17f, 2.34f, -.058f},
                           {0, 2.72f, -.058f},
                           {.17f, 2.34f, -.058f},
                           {.34f, 2.96f, -.058f}};
  for (std::size_t i = 1; i < std::size(points); ++i) {
    const auto a = points[i - 1], c = points[i];
    b.panel((a + c) * .5f, (c - a) * .5f, normalized(cross(c - a, z)) * .043f,
            -z, yellow);
  }
}

void signals(Builder &b, const ModelInfo &info) {
  // Deduplicate flares that occupy a single physical aperture. Treat the
  // lenses as unlit. The existing dynamic light path owns the aspects.
  std::vector<Point3> slots;
  for (const auto p : info.light_positions) {
    if (!(p.y > 2 && p.y < 12 && std::abs(p.x) < 1.3f && std::abs(p.z) < 1.3f))
      continue;
    if (std::none_of(slots.begin(), slots.end(),
                     [&](Point3 q) { return length(p - q) < .05f; }))
      slots.push_back(p);
    if (slots.size() == 16)
      break;
  }
  if (slots.empty())
    return;
  auto low = slots.front(), high = low;
  for (const auto p : slots) {
    low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
    high = {std::max(high.x, p.x), std::max(high.y, p.y),
            std::max(high.z, p.z)};
  }
  const auto center = (low + high) * .5f;
  b.post({0, -.3f, 0}, {0, center.y, .04f}, .123f, concrete, 8);
  b.box({center.x, center.y, low.z + .167f},
        {high.x - low.x + .38f, high.y - low.y + .45f, .286f}, black);
  for (const auto p : slots) {
    b.post(p + z * .03f, p - z * .016f, .094f, iron, 8);
    b.disk(p - z * .018f, .075f, black, 12);
    b.box(p + y * .101f - z * .061f, {.205f, .02f, .168f}, iron);
  }
}

void crossing(Builder &b) {
  b.post({0, -.27f, 0}, {0, 2.84f, 0}, .061f, rail, 8);
  for (float side : {-1.f, 1.f}) {
    const auto dir = normalized(x + y * side * .59f);
    const auto transverse = cross(dir, z);
    const auto point = Point3{0, 2.56f, -.096f - side * .009f};
    b.panel(point, dir * .84f, transverse * .086f, -z, white);
    for (float end : {-1.f, 1.f})
      b.panel(point + dir * (end * .62f) - z * .005f, dir * .22f,
              transverse * .086f, -z, red);
  }
  b.box({0, 1.7f, -.136f}, {.5f, .49f, .24f}, black);
  b.disk({0, 1.7f, -.26f}, .151f, iron, 16);
  b.disk({0, 1.7f, -.27f}, .123f, 0x4b2725, 16);
}

} // namespace

std::shared_ptr<const Mesh> railway_standin(const ModelInfo &info,
                                            std::string_view stem) {
  Builder b;
  if (stem.starts_with("ew190_"))
    turnout(b, info);
  else if (stem == "prellbock")
    buffer(b);
  else if (stem == "ra11")
    shunting_marker(b);
  else if (stem == "oberleitung_aufhaengung")
    hangers(b);
  else if (stem == "oberleitung_turmmast")
    mast(b, true, false);
  else if (stem == "oberleitung_gittermast" ||
           stem == "oberleitung_gittermast_lang")
    mast(b, false, stem.ends_with("_lang"));
  else if (stem == "hs64_andreaskreuz_elektro")
    crossing(b);
  else if (stem.starts_with("sv_esig_") || stem.starts_with("sv_bksig_") ||
           stem.starts_with("hl-hsig_") || stem.starts_with("hl-vsig_"))
    signals(b, info);
  else if (stem.starts_with("klp_") || stem.starts_with("s-bahn_")) {
    const bool ramp = stem.ends_with("stromschienenauflauf_l") ||
                      stem.ends_with("stromschienenauflauf_r");
    if (ramp || stem.ends_with("stromschienentraeger_l") ||
        stem.ends_with("stromschienentraeger_r"))
      conductor(b, stem.starts_with("klp_"), stem.ends_with("_l"), ramp);
  }
  return b.finish();
}
} // namespace openbus::assets::detail
