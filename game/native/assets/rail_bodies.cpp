#include "detail.hpp"
#include "geometry.hpp"

namespace openbus::assets::detail {
namespace {

using geometry::Builder;
using geometry::Color;
using geometry::x;
using geometry::y;
using geometry::z;
constexpr Color steel = 0x636b70, under = 0x2c3136, tyre = 0x46484b,
                face = 0x323e48;
constexpr Color cream = 0xe6dfc8, silver = 0xa6adb1, ochre = 0xd2a431;
constexpr Color window = 0x576c74, black = 0x212428, red = 0xa4312d,
                petrol = 0x295e67;

Color enamel(std::string_view stem) {
  if (stem.ends_with("_ob"))
    return petrol;
  if (stem.ends_with("_gb"))
    return 0x456454;
  if (stem.ends_with("_mi"))
    return 0x599d96;
  if (stem.ends_with("_ir"))
    return 0x315579;
  if (stem.ends_with("_or"))
    return 0xc14b40;
  return red;
}

struct Length {
  float start, end;
  float span() const { return end - start; }
  float mid() const { return (end + start) * .5f; }
};

// The couplers are the actual alignment contract. Keep a short buffer
// zone at each end so neighbouring body shells can yaw independently.
void running_gear(Builder &b, const RailSpec &spec, Length body) {
  b.box({0, .865f, body.mid()}, {2.45f, .29f, body.span()}, under);
  b.box({0, .628f, body.mid()},
        {2.15f, .51f, std::min(6.8f, body.span() * .34f)}, steel);
  for (float side : {-1.f, 1.f}) {
    const float end = side < 0 ? body.start : body.end;
    const float pin = side < 0 ? spec.back : spec.front;
    b.box({0, .935f, (end + pin) * .5f},
          {.29f, .18f, std::abs(pin - end) + .04f}, under);
    for (float corner : {-1.f, 1.f}) {
      b.box({corner * .86f, .967f, (end + pin) * .5f},
            {.14f, .14f, std::abs(pin - end)}, steel);
      b.box({corner * .86f, .967f, pin - side * .048f}, {.33f, .26f, .056f},
            under);
    }
  }
  const auto half = std::min(spec.front, -spec.back);
  float bogie = std::min(spec.bogie, half - 1.37f);
  if (bogie < .1f)
    return;
  // Local OVHs sometimes repeat another class's axle list. Only use
  // plausible spacing about the inferred bogie, never outside the ends.
  float pitch = 1.04f;
  if (spec.axles.size() == 4 && std::abs(spec.axles[0]) < half - .39f)
    pitch =
        std::clamp(std::abs(spec.axles[0] - spec.axles[1]) * .5f, .76f, 1.25f);
  pitch = std::min({pitch, half - bogie - .45f, bogie - .46f});
  if (pitch < .5f)
    return;
  const float r = std::clamp(spec.wheel_diameter * .5f, .37f, .46f);
  for (float section : {-1.f, 1.f}) {
    const float c = section * bogie;
    b.box({0, .60f, c}, {2.01f, .267f, 2 * pitch + .38f}, under);
    for (float edge : {-1.f, 1.f}) {
      const auto n = x * edge;
      b.box({edge * .963f, .553f, c}, {.176f, .178f, 2 * pitch + .21f}, tyre);
      for (float pair : {-1.f, 1.f}) {
        const auto p = Point3{edge * .753f, r, c + pitch * pair};
        b.post(p - n * .073f, p + n * .074f, r, tyre, 10);
        b.post(p + n * .074f, p + n * .27f, r * .337f, under, 8);
        b.box(p + n * .30f, {.09f, .24f, .223f}, steel);
      }
    }
  }
}

void arched_roof(Builder &b, Length body, float w, float h) {
  // h is the eave. A shallow five-panel arch keeps a dark roof line
  // visible when viewed from the upper deck of the bus.
  constexpr float knots[] = {-1, -.94f, -.72f, .72f, .94f, 1};
  constexpr float rise[] = {0, .152f, .265f, .265f, .152f, 0};
  const auto at = [&](std::size_t i, float s) {
    return Point3{knots[i] * w, h + rise[i], s};
  };
  for (std::size_t i = 1; i < std::size(knots); ++i) {
    b.quad(at(i - 1, body.start), at(i, body.start), at(i, body.end),
           at(i - 1, body.end), y, steel);
    for (float end : {body.start, body.end})
      b.polygon({0, h, end}, at(i - 1, end), at(i, end), end > 0 ? z : -z,
                steel);
  }
}

void lenses(Builder &b, Length body, const Model &model) {
  // Retain the original light positions and variables independently of
  // the generated shell. Each lens has a small barrel to meet the face.
  for (const auto &light : model.lights()) {
    if (light.kind != LightKind::Flare ||
        !light.variable.starts_with("lights_"))
      continue;
    auto p = light.position;
    if (std::abs(p.x) > 1.39f || p.y < 1.f || p.y > 3.99f)
      continue;
    const float e = p.z < 0 ? body.start : body.end;
    if (std::abs(p.z - e) > .82f)
      continue;
    const auto n = p.z < 0 ? -z : z;
    const auto base = Point3{p.x, p.y, e};
    const auto tip = base + n * std::clamp(dot(n, p - base), .035f, .19f);
    const bool tail = light.variable.starts_with("lights_red");
    const Color tint = (tail ? 0x872021u : 0xbeb8a4u) + (p.z < 0 ? 1u : 0u);
    b.material(tint, std::string(tail ? "lights_red_" : "lights_white_") +
                         (p.z < 0 ? "rear" : "front"));
    b.post(base, tip, tail ? .094f : .127f, under, 8);
    b.post(tip, tip + n * .014f, tail ? .072f : .104f, tint, 8);
  }
}

void coach(Builder &b, Length body, Color color, bool two_levels, bool cab,
           bool subway) {
  const float w = subway ? 1.34f : 1.414f;
  const float h = two_levels ? 4.18f : subway ? 3.24f : 3.73f;
  const auto wall = two_levels ? 0x406551u : subway ? silver : cream;
  b.box({0, (h + 1) * .5f, body.mid()}, {2 * w, h - 1, body.span()}, wall);
  arched_roof(b, body, w, h);
  b.material(window, "passenger_glass");
  for (float side : {-1.f, 1.f}) {
    const auto n = x * side;
    const auto frontage = n * w + z * body.mid();
    b.panel(frontage + n * .008f + y * 1.448f, z * (body.span() * .5f),
            y * .438f, n, color);
    b.panel(frontage + n * .008f + y * (h - .129f), z * (body.span() * .5f),
            y * .084f, n, color);
    const int rows = two_levels ? 2 : 1;
    const int bays = std::clamp(static_cast<int>(body.span() / 1.84f), 6, 14);
    const float stride = (body.span() - .41f) / static_cast<float>(bays);
    for (int i = 0; i < bays; ++i) {
      const auto base = n * w + z * (body.start + .205f +
                                     stride * (static_cast<float>(i) + .5f));
      const auto panel = [&](float height, float out, float width, float radius,
                             Color tint) {
        b.panel(base + y * height + n * out, z * width, y * radius, n, tint);
      };
      if (i == 0 || i == bays - 1 || (subway && i == bays / 2)) {
        const auto half = std::min(stride * .42f, subway ? .727f : .64f);
        panel(2.02f, .025f, half, 1.01f, under);
        panel(2.02f, .035f, half - .045f, .97f, color);
        panel(2.453f, .045f, half - .123f, .425f, window);
        panel(2.02f, .055f, .015f, 1.f, under);
        b.box(base + y * .99f + n * .031f, {.144f, .08f, 2 * half + .02f},
              steel);
        continue;
      }
      for (int level = 0; level < rows; ++level) {
        const auto mid = two_levels ? (level ? 3.375f : 1.825f)
                         : subway   ? 2.38f
                                    : 2.55f;
        const auto hh = two_levels ? .418f : .55f;
        panel(mid, .025f, stride * .406f, hh, face);
        panel(mid, .035f, stride * .362f, hh - .054f, window);
        panel(mid + hh * .39f, .045f, stride * .37f, .018f, silver);
      }
    }
    const auto end = z * side;
    const auto front = end * (side > 0 ? body.end : -body.start);
    if (cab && side > 0) {
      b.panel(front + end * .024f + y * 2.704f, x * 1.14f, y * .413f, end,
              face);
      b.panel(front + end * .035f + y * 2.704f, x * .047f, y * .427f, end,
              cream);
    } else {
      b.box(front + end * .028f + y * 2.14f, {1.18f, 2.28f, .13f}, under);
      b.panel(front + end * .101f + y * 2.14f, x * .48f, y * 1.02f, end, steel);
      b.panel(front + end * .111f + y * 2.47f, x * .362f, y * .367f, end, face);
    }
  }
  for (int i = -1; i <= 1; ++i)
    b.box(
        {0, h + .294f, body.mid() + static_cast<float>(i) * body.span() * .27f},
        {1.18f, .09f, .62f}, silver);
}

void locomotive(Builder &b, Length body, const ModelInfo &info, Color color,
                bool electric) {
  constexpr float w = 1.41f, h = 3.82f;
  b.box({0, (h + 1) * .5f, body.mid()}, {2 * w, h - 1, body.span()}, color);
  arched_roof(b, body, w, h);
  for (float side : {-1.f, 1.f}) {
    const auto end = z * side;
    const auto p = z * (side > 0 ? body.end : body.start);
    b.panel(p + y * 3.038f + end * .014f, x * 1.23f, y * .44f, end, cream);
    b.panel(p + y * 3.038f + end * .024f, x * 1.13f, y * .358f, end, face);
    b.panel(p + y * 3.038f + end * .034f, x * .049f, y * .40f, end, cream);
    b.panel(p + y * 2.157f + end * .014f, x * w, y * .095f, end, cream);
    b.panel(p + y * 1.263f + end * .014f, x * 1.28f, y * .081f, end, steel);
    const auto n = x * side;
    const auto flank = n * w + z * body.mid();
    b.panel(flank + y * 2.157f + n * .013f, z * (body.span() * .5f), y * .095f,
            n, cream);
    const auto slats = body.span() * .5f - 2.93f;
    b.panel(flank + y * 3.045f + n * .014f, z * slats, y * .511f, n, under);
    for (int i = -4; i <= 4; ++i)
      b.panel(flank + y * (3.045f + .105f * static_cast<float>(i)) + n * .024f,
              z * slats, y * .03f, n, steel);
    for (float at : {-1.f, 1.f}) {
      const auto cab = flank + z * ((body.span() * .5f - .817f) * at);
      b.panel(cab + y * 3.038f + n * .018f, z * .618f, y * .368f, n, face);
      const auto door = cab - z * (at * 1.2f);
      b.panel(door + y * 2.28f + n * .025f, z * .423f, y * 1.19f, n, under);
      b.panel(door + y * 2.28f + n * .035f, z * .393f, y * 1.164f, n, color);
      b.panel(door + y * 3.038f + n * .045f, z * .307f, y * .345f, n, face);
      b.panel(door + y * 1.405f + n * .045f, z * .254f, y * .14f, n, steel);
    }
  }
  if (electric) {
    // The skyline uses a folded collector. Overhead wire contact and
    // traction power remain separate concerns of a rail simulation.
    for (float side : {-1.f, 1.f}) {
      const auto base = Point3{0, 4.174f, side * 3.99f};
      b.box(base, {1.59f, .192f, 2.57f}, under);
      for (float edge : {-1.f, 1.f}) {
        const auto origin = base + x * (edge * .55f);
        const auto elbow = origin + y * .421f - z * (side * 1.31f);
        b.post(origin, elbow, .044f, red, 4);
        b.post(elbow, origin + y * .803f, .044f, red, 4);
      }
      b.box(base + y * .804f, {1.86f, .054f, .169f}, steel);
    }
  } else
    for (const auto &e : info.emitters) {
      if (e.position.y < h + .35f || e.position.y > 5 ||
          std::abs(e.position.x) > 1 ||
          std::abs(e.position.z - body.mid()) > body.span() * .49f)
        continue;
      b.post({e.position.x, h + .25f, e.position.z}, e.position - y * .033f,
             .184f, steel, 8);
      b.post(e.position - y * .033f, e.position - y * .008f, .127f, black, 8);
    }
}

void freight(Builder &b, Length body, bool tank, bool loaded) {
  const auto p = z * body.mid();
  if (tank) {
    const auto start = y * 2.265f + z * (body.start + .331f),
               end = y * 2.265f + z * (body.end - .331f);
    b.post(start, end, 1.246f, silver, 20);
    for (float side : {-1.f, 1.f}) {
      const auto cap = side < 0 ? start : end;
      b.post(cap, cap + z * (side * .194f), 1.12f, silver, 20);
      b.post(cap + z * (side * .194f), cap + z * (side * .255f), .873f, silver,
             20);
      b.box(p + y * 2.176f + x * (side * 1.243f), {.061f, .424f, 2.88f},
            0x865e36);
    }
    for (float t : {-.36f, .36f}) {
      const auto strap = p + z * (body.span() * t);
      b.box(strap + y * 1.132f, {2.32f, .45f, .22f}, under);
      b.post(strap + y * 2.265f - z * .042f, strap + y * 2.265f + z * .042f,
             1.254f, steel, 20);
    }
    b.box(p + y * 3.54f, {1.334f, .097f, 3.059f}, steel);
    b.post(p + y * 3.589f, p + y * 3.813f, .316f, under, 10);
    return;
  }
  const Color panel = 0x87503e, framing = 0x68392d;
  for (float side : {-1.f, 1.f}) {
    b.box(p + y * 2.018f + x * (side * 1.351f), {.08f, 2.08f, body.span()},
          panel);
    b.box(p + y * 3.102f + x * (side * 1.351f), {.139f, .121f, body.span()},
          framing);
    b.box(y * 2.032f + z * (side > 0 ? body.end : body.start),
          {2.702f, 2.074f, .093f}, framing);
    for (int k = 0; k <= 11; ++k)
      b.box({side * 1.41f, 2.019f,
             body.start + body.span() * static_cast<float>(k) / 11},
            {.086f, 2.09f, .072f}, framing);
  }
  if (loaded) {
    for (int i = 0; i < 5; ++i) {
      const auto a = z * (body.start + body.span() * static_cast<float>(i) / 5);
      const auto d = a + z * (body.span() * .2f);
      const auto tip = (a + d) * .5f + y * (i % 2 ? 3.49f : 3.32f) +
                       x * (i % 2 ? .239f : -.134f);
      for (float side : {-1.f, 1.f}) {
        const auto low = y * 2.97f + x * (side * 1.339f),
                   edge = side < 0 ? a : d;
        b.polygon(a + low, d + low, tip, y, black);
        b.polygon(edge + y * 2.97f - x * 1.339f, edge + y * 2.97f + x * 1.339f,
                  tip, y, under);
      }
    }
  }
}
} // namespace

std::shared_ptr<const Mesh> rolling_standin(const Model &model,
                                            const RailSpec &spec) {
  const auto &info = model.info();
  const auto family = key(info.source.parent_path().filename().string());
  const auto stem = key(info.source.stem().string());
  const bool unit = family.starts_with("hh109_u-bahn ") ||
                    family.starts_with("hh109_s-bahn ") ||
                    family == "dbc_chicago_trains";
  const bool local = family == "dgbgqe";
  const bool motor = family == "br218" || family == "br243";
  if (!(unit || local || motor || family == "bm238" || family == "gueterwagen"))
    return {};
  Builder b;
  if (local && stem.ends_with("_portal")) {
    b.box(y * 2.331f, {2.56f, 3.521f, 2.36f}, under);
    for (int i = -3; i <= 3; ++i)
      b.box({0, 2.34f, static_cast<float>(i) * .312f}, {2.654f, 3.61f, .11f},
            tyre);
    b.box(y * .493f, {2.154f, .54f, 2.36f}, steel);
    return b.finish();
  }
  const float gap = motor ? .55f : unit ? .316f : .218f;
  const Length body{spec.back + gap, spec.front - gap};
  if (body.span() < 6 || body.span() > 31 || body.start >= 0 || body.end <= 0)
    return {};
  running_gear(b, spec, body);
  if (family == "gueterwagen")
    freight(b, body, stem == "zas", stem.ends_with("_load"));
  else if (motor)
    locomotive(b, body, info, enamel(stem), family == "br243");
  else
    coach(b, body, unit ? ochre : enamel(stem), local,
          unit || stem.ends_with("_front"), unit);
  lenses(b, body, model);
  return b.finish();
}

} // namespace openbus::assets::detail
