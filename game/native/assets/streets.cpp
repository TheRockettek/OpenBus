#include "detail.hpp"
#include "geometry.hpp"

namespace openbus::assets {
namespace {
std::string_view channel_for(std::string_view variable) {
  if (variable == "red" || variable == "dontwalk")
    return "signal_red";
  if (variable == "yellow")
    return "signal_amber";
  if (variable == "green" || variable == "green_arrow" || variable == "walk")
    return "signal_green";
  return {};
}
bool neutral_lamp(Point3 color) {
  const auto peak = std::max({color.x, color.y, color.z});
  return peak > .01f && std::min({color.x, color.y, color.z}) >= .75f * peak;
}
} // namespace

Point3 standin_signal_color(const ModelInfo &info, std::string_view channel) {
  if (channel.empty())
    return {};
  for (const auto &lens : info.signal_lenses) {
    if (channel_for(lens.variable) != channel)
      continue;
    const auto c = lens.color;
    const auto peak = std::max({c.x, c.y, c.z});
    if (!(peak > .01f && peak <= 1.0f) || std::min({c.x, c.y, c.z}) < 0)
      continue;
    const auto gain = neutral_lamp(c)             ? 1.55f
                      : channel == "signal_green" ? 1.6f
                                                  : 2.f;
    // Approximate transfer from byte RGB to linear emission. The
    // brightest channel carries the desired luminance of the aperture.
    const auto n = c / peak;
    return Point3{n.x * n.x, n.y * n.y, n.z * n.z} * gain;
  }
  if (channel == "signal_red")
    return {2, .025f, .012f};
  if (channel == "signal_amber")
    return {2, .8f, .015f};
  if (channel == "signal_green")
    return {.014f, 1.6f, .15f};
  return {};
}
} // namespace openbus::assets

namespace openbus::assets::detail {
namespace {
using namespace geometry;

// Original low-poly street equipment. Positions are local to the owning SCO,
// including lamp offsets relative to poles and signal heads on arm sockets.
constexpr Color steel = 0x78868a, silver = 0xaeb5b1, iron = 0x344145,
                dark = 0x182629, white = 0xf2f4e9, red = 0xc53028,
                blue = 0x225387, green = 0x256145, yellow = 0xface36,
                orange = 0xeb6b24, stone = 0x8d8d80, lamp = 0xffebbc,
                window = 0x627884, glass = 0x718f93, timber = 0x97654a;
using Name = std::string_view;

struct Build : Builder {
  Build() {
    decorate = [](Material &m, Color c) {
      if (c == lamp)
        m.name = "lamp";
      if (c == window)
        m.name = "room";
      if (c == glass) {
        m.blend = m.double_sided = true;
        m.diffuse[3] = .31f;
      }
      if (c == steel || c == silver || c == glass || c == window) {
        m.specular = {.21f, .23f, .25f};
        m.power = c == glass ? 50.f : 24.f;
      }
    };
  }
};

// A sign plane as seen from outside. Positive depth is toward the reader.
struct Face {
  Build &b;
  Point3 p, n, u;
  Face(Build &builder, Point3 center, Point3 normal)
      : b(builder), p(center), n(normal), u(cross(n, y)) {}
  Point3 at(float dx, float dy, float dz) const {
    return p + u * dx + y * dy + n * dz;
  }
  void rect(float w, float h, Color color, float dx = 0, float dy = 0,
            float dz = 0) const {
    b.panel(at(dx, dy, dz), u * (w * .5f), y * (h * .5f), n, color);
  }
  void circle(float r, Color color, float dx = 0, float dy = 0, float dz = 0,
              unsigned sides = 16, float offset = 0) const {
    const auto c = at(dx, dy, dz);
    auto v = [&](unsigned i) {
      const float a = offset + turn * float(i) / float(sides);
      return c + (u * std::cos(a) + y * std::sin(a)) * r;
    };
    auto last = v(0);
    for (unsigned i = 1; i <= sides; ++i) {
      auto next = v(i);
      b.polygon(c, last, next, n, color);
      last = next;
    }
  }
  void stripe(float x0, float y0, float x1, float y1, float width, Color color,
              float depth) const {
    const auto a = at(x0, y0, depth), d = at(x1, y1, depth);
    b.panel((a + d) * .5f, (d - a) * .5f,
            normalized(cross(n, d - a)) * (.5f * width), n, color);
  }
  void arrow(float dx, float dy, float scale, Color color, float dz) const {
    const auto c = p + n * dz, d = normalized(u * dx + y * dy) * scale,
               s = cross(n, d);
    b.panel(c - d * .20f, d * .80f, s * .19f, n, color);
    b.polygon(c + d, c + d * .13f + s * .66f, c + d * .13f - s * .66f, n,
              color);
  }
  void label(unsigned slot, float w, float h, float dx, float dy, float depth,
             float du = 1, float dv = 1) const {
    if (slot > 7)
      return;
    const auto color = 0xf9fffeu - slot;
    const auto index = b.material(color, "label_" + std::to_string(slot));
    b.mesh->materials[index].blend = true;
    const auto first = b.mesh->vertices.size();
    rect(w, h, color, dx, dy, depth);
    for (auto i = first; i < b.mesh->vertices.size(); ++i) {
      auto &v = b.mesh->vertices[i];
      v.u = .5f + (v.u - .5f) * du;
      v.v = .5f + (v.v - .5f) * dv;
    }
  }
};

void pole(Build &b, float h, Color paint = steel, float r = .068f,
          float base = 0) {
  b.post(y * (base - .38f), y * h, r, paint, 6);
  b.post(y * (base - .27f), y * (base + .41f), r * 1.5f, iron, 6);
}

void caption(const Face &, Name, float, float, float, Color, float);

void play_signals(Build &b, const ModelInfo &info, Name id) {
  const auto &lenses = info.signal_lenses;
  if (lenses.empty() || lenses.size() > 8)
    return;
  constexpr Color stop = 0x5f1914, wait = 0x6d450e, go = 0x154128;
  bool valid = true;
  for (const auto &lens : lenses)
    valid &= length(lens.position) < 3 && std::abs(lens.direction.y) < .1f &&
             length(lens.direction) > .99f;
  if (!valid)
    return;
  const auto first = lenses.front().position;
  if (length(first) > .10f)
    b.post({}, first - lenses.front().direction * .13f, .038f, iron, 6);
  const bool pair = lenses.size() == 2 && lenses[0].variable == "walk";
  const bool crossing = pair || id == "2_ampel_2_fuss";
  const bool right_turn =
      id.starts_with("obj_tl_car5r") || id.find("rechts") != Name::npos;
  const bool left_turn =
      id.starts_with("obj_tl_car3l") || id.find("links") != Name::npos;
  auto previous = first;
  for (const auto &lens : lenses) {
    const auto n = normalized(Point3{lens.direction.x, 0, lens.direction.z});
    const auto right = cross(n, y);
    const bool halt = lens.variable == "red" || lens.variable == "dontwalk";
    const auto channel = channel_for(lens.variable);
    if (channel.empty())
      continue;
    const bool transit = neutral_lamp(lens.color) && !crossing;
    const auto color = transit ? (halt                        ? 0x414244u
                                  : lens.variable == "yellow" ? 0x444546u
                                                              : 0x454648u)
                       : halt  ? stop
                       : lens.variable == "yellow" ? wait
                                                   : go;
    b.material(color, std::string(channel));
    auto p = lens.position;
    if (pair)
      p += right * (halt ? -.135f : .135f);
    if (length(previous - p) > .06f)
      b.post(previous - n * .16f, p - n * .16f, .035f, iron, 6);
    previous = p;
    const float r = pair ? .128f : .147f;
    const Point3 size = std::abs(n.x) > .7f ? Point3{.16f, r * 2, r * 2}
                                            : Point3{r * 2, r * 2, .16f};
    b.box(p - n * .088f, size, dark);
    b.box(p + y * (r - .009f) + n * .028f, {size.x, .017f, size.z}, iron);
    const Face face(b, p, n);
    if (crossing && halt) {
      face.rect(.103f, .090f, color, 0, -.036f);
      for (int k = -2; k <= 1; ++k)
        face.rect(.018f, .082f, color, .025f * float(k) + .012f, .048f);
      face.stripe(.037f, -.055f, .085f, .003f, .026f, color, .001f);
    } else if (crossing) {
      face.circle(.026f, color, .01f, .076f, .001f, 8);
      face.stripe(0, .047f, -.018f, -.014f, .042f, color, 0);
      face.stripe(-.022f, -.006f, -.069f, -.081f, .023f, color, .001f);
      face.stripe(-.018f, -.01f, .052f, -.083f, .023f, color, .001f);
      face.stripe(-.06f, .04f, .065f, .009f, .018f, color, .002f);
    } else if (transit) {
      if (id.starts_with("2_ampel_bus_a"))
        caption(face, "A", .111f, .159f, 0, color, .003f);
      else if (id.starts_with("2_ampel_bus_t"))
        caption(face, "T", .111f, .159f, 0, color, .003f);
      else if (id == "2_ampel_1_bus_v")
        caption(face, "V", .111f, .159f, 0, color, .003f);
      else if (halt)
        face.rect(.204f, .037f, color);
      else if (lens.variable == "yellow")
        face.circle(.042f, color, 0, 0, 0, 10);
      else if (id.find("schraeg") != Name::npos) {
        const float side = id.find("schraegr") != Name::npos ? .068f : -.068f;
        face.stripe(-side, -.072f, side, .072f, .037f, color, 0);
      } else
        face.rect(.037f, .204f, color);
    } else if (lens.variable == "green_arrow")
      face.arrow(right_turn ? 1.f : -1.f, 0, .109f, color, .003f);
    else if (left_turn || (right_turn && !id.starts_with("obj_tl_")))
      face.arrow(right_turn ? 1.f : -1.f, 0, .109f, color, .003f);
    else if (id.starts_with("2_ampel_3_gerade"))
      face.arrow(0, 1, .109f, color, .003f);
    else
      face.circle(.111f, color);
  }
}

void road_light(Build &b, const ModelInfo &info, Name id) {
  const auto &bulbs = info.light_positions;
  if (bulbs.empty() || bulbs.size() > 8)
    return;
  for (auto p : bulbs)
    if (!(length(p) < 28 && p.y >= -.7f && p.y < 20))
      return;
  const bool hung = id.starts_with("lhs") || id.starts_with("lhd");
  const bool loose = id == "lnna1" || id == "obj_light_depot" ||
                     id.starts_with("obj_streetlight_tunnel");
  const bool pair = id.starts_with("obj_streetlight_double");
  const bool globe = pair || id == "obj_streetlight_single" || id == "lmo4";
  float h = bulbs[0].y;
  if (!loose && !hung) {
    if (h < 1)
      return;
    // The two LSSS entries share local emitter coordinates. In the
    // older map the pivot sits about four metres above ground.
    const float base = id == "lsss" ? -4.05f : 0.f;
    pole(b, h - (globe ? .29f : .85f), globe ? iron : steel,
         h > 6 ? .093f : .064f, base);
  }
  if (hung) {
    float lo = -7.2f, hi = 7.2f;
    for (auto p : bulbs) {
      lo = std::min(lo, p.x - 1.5f);
      hi = std::max(hi, p.x + 1.5f);
    }
    b.post({lo, h + .29f, 0}, {hi, h + .29f, 0}, .013f, iron, 4);
    // LHD1 alone explicitly includes the posts in its description.
    if (id == "lhd1")
      for (const float dx : {lo, hi}) {
        b.post({dx, -.35f, 0}, {dx, h + .39f, 0}, .081f, steel, 6);
        b.post({dx, -.20f, 0}, {dx, .43f, 0}, .13f, iron, 6);
      }
  }
  for (auto p : bulbs) {
    const auto span = Point3{p.x, 0, p.z};
    if (globe) {
      if (length(span) > .18f)
        b.post(y * (h - .31f), p - y * .26f, .045f, iron, 6);
      b.post(p - y * .31f, p - y * .16f, .09f, iron, 6);
      b.post(p - y * .17f, p + y * .18f, .141f, lamp, 8);
      b.post(p + y * .18f, p + y * .24f, .175f, iron, 8);
      continue;
    }
    if (!loose && !hung) {
      const auto joint = y * (h + .12f) + span * .23f;
      b.post(y * (h - .91f), joint, .068f, steel, 6);
      b.post(joint, p + y * .14f, .059f, steel, 6);
      b.post(y * (h - 1.48f), span * .49f + y * (h + .12f), .027f, steel, 5);
    }
    if (hung)
      b.post(p + y * .06f, p + y * .31f, .032f, steel, 5);
    const bool along = std::abs(span.z) > std::abs(span.x);
    const auto size =
        along ? Point3{.43f, .13f, 1.06f} : Point3{1.25f, .13f, .42f};
    b.box(p + y * .11f, size, iron);
    b.box(p + y * .018f, {size.x * .84f, .064f, size.z * .82f}, lamp);
  }
}

void support(Build &b, Name id) {
  if (id.starts_with("obj_att_rod_")) {
    float length = id.ends_with("long")   ? 8.48f
                   : id.ends_with("med")  ? 6.98f
                   : id.ends_with("stub") ? 4.f
                                          : 5.46f;
    b.post({}, -z * length, .067f, steel, 6);
    b.post(-y * .62f, -z * 1.62f, .052f, steel, 6);
    b.post(-z * 1.67f, -z * 1.67f - y * .22f, .042f, iron, 5);
    return;
  }
  if (id.starts_with("obj_pole_street"))
    pole(b, 2.48f, steel, .037f);
  else if (id == "obj_pole_med" || id == "obj_pole_large")
    pole(b, id.ends_with("med") ? 3.83f : 5.14f);
  else if (id == "obj_pole_yellow")
    pole(b, .95f, yellow, .09f);
  else if (id == "strsgnpn")
    pole(b, 3.22f, silver, .04f);
  else {
    if (id.starts_with("2_"))
      id.remove_prefix(2);
    if (!id.starts_with("m"))
      return;
    const bool arm = id.starts_with("m5b");
    const float h = id == "m4g"    ? 4.f
                    : id == "m12g" ? 12.f
                    : id == "m8g"  ? 8.f
                    : id == "m6g"  ? 6.f
                    : arm          ? 5.795f
                                   : 5.f;
    pole(b, h, steel, h > 7 ? .102f : .07f);
    if (arm) {
      const auto a = y * h;
      const float length = id == "m5bl" ? 7.4f : id == "m5bm" ? 5.6f : 4.05f;
      b.post(a, a + x * length, .061f, steel, 6);
      b.post(a - y * .72f, a + x * .96f, .051f, steel, 6);
      if (id == "m5b2" || id == "m5b3") {
        b.post(a + x * length, a + x * 6.95f, .059f, steel, 6);
        b.post(a + x * 4.f, a + x * 4.f + y * .39f, .035f, steel, 5);
      }
    }
  }
}

// Simple hand-lettered plates use a compact independent 3x5 stencil.
// Variable street and station names use the actual declared font instead.
void caption(const Face &f, Name text, float width, float height, float dy,
             Color ink, float depth) {
  if (text.empty())
    return;
  const auto pattern = [](char c) -> unsigned {
    switch (c) {
    case 'A':
      return 0b010101111101101;
    case 'B':
      return 0b110101110101110;
    case 'C':
      return 0b111100100100111;
    case 'D':
      return 0b110101101101110;
    case 'E':
      return 0b111100110100111;
    case 'F':
      return 0b111100110100100;
    case 'H':
      return 0b101101111101101;
    case 'I':
      return 0b111010010010111;
    case 'K':
      return 0b101101110101101;
    case 'L':
      return 0b100100100100111;
    case 'M':
      return 0b101111111101101;
    case 'N':
      return 0b101111111111101;
    case 'O':
      return 0b111101101101111;
    case 'P':
      return 0b111101111100100;
    case 'R':
      return 0b110101110101101;
    case 'S':
      return 0b111100111001111;
    case 'T':
      return 0b111010010010010;
    case 'U':
      return 0b101101101101111;
    case 'V':
      return 0b101101101101010;
    case 'W':
      return 0b101101111111101;
    case 'Y':
      return 0b101101010010010;
    case 'Z':
      return 0b111001010100111;
    case '0':
      return 0b111101101101111;
    case '1':
      return 0b010110010010111;
    case '2':
      return 0b111001111100111;
    case '3':
      return 0b111001111001111;
    case '4':
      return 0b101101111001001;
    case '5':
      return 0b111100111001111;
    case '6':
      return 0b111100111101111;
    case '7':
      return 0b111001010010010;
    case '8':
      return 0b111101111101111;
    case '9':
      return 0b111101111001111;
    default:
      return 0;
    }
  };
  const float dx = width / (float(text.size()) * 4 - 1), step = height * .20f;
  float offset = -width * .5f;
  for (const char c : text) {
    const auto bits = pattern(c);
    for (int row = 0; row < 5; ++row) {
      auto on = [&](int col) {
        return (bits & (1u << (14 - row * 3 - col))) != 0;
      };
      for (int col = 0; col < 3; ++col) {
        if (!on(col))
          continue;
        const auto start = col;
        while (col < 2 && on(col + 1))
          ++col;
        f.rect(dx * float(col - start + 1), step * 1.01f, ink,
               offset + dx * .5f * float(col + 1 + start),
               dy + float(2 - row) * step, depth);
      }
    }
    offset += dx * 4;
  }
}

void plate(const Face &f, float width, float height, Color color) {
  const auto size = std::abs(f.n.x) > .7f ? Point3{.026f, height, width}
                                          : Point3{width, height, .026f};
  f.b.box(f.p - f.n * .018f, size, steel);
  f.rect(width, height, color);
}

void stop_plate(const Face &face) {
  face.circle(.383f, white, 0, 0, 0, 8, turn / 16);
  face.circle(.348f, red, 0, 0, .003f, 8, turn / 16);
  caption(face, "STOP", .55f, .152f, 0, white, .007f);
  Face(face.b, face.p - face.n * .007f, -face.n)
      .circle(.383f, silver, 0, 0, 0, 8, turn / 16);
}

void american_sign(Build &b, const ModelInfo &info, Name id) {
  const bool street = id == "med" || id == "large" || id == "small";
  if (street) {
    const auto width = id == "large" ? 2.87f : id == "small" ? 1.68f : 2.33f;
    for (float side : {-1.f, 1.f}) {
      const Face f(b, x * (.031f * side), x * side);
      f.rect(width, .43f, white);
      f.rect(width - .04f, .39f, green, 0, 0, .003f);
      if (!info.text_textures.empty())
        f.label(0, width - .14f, .315f, 0, 0, .007f, 1, .34f);
    }
    return;
  }
  const Face f(b, {.046f, 2.298f, 0}, x);
  if (id == "stop")
    stop_plate(f);
  else if (id == "onewayl" || id == "onewayr") {
    plate(f, 1.06f, .37f, white);
    f.rect(1.01f, .32f, dark, 0, 0, .002f);
    const auto sign = id.ends_with("l") ? -1.f : 1.f;
    f.rect(.69f, .106f, white, -sign * .075f, 0, .005f);
    b.polygon(f.at(sign * .46f, 0, .006f), f.at(sign * .215f, .139f, .006f),
              f.at(sign * .215f, -.139f, .006f), x, white);
  } else if (id == "donotenter") {
    plate(f, .76f, .76f, white);
    f.circle(.344f, red, 0, 0, .003f);
    f.rect(.529f, .132f, white, 0, 0, .007f);
  } else if (id == "noturnl" || id == "noturnr") {
    plate(f, .71f, .76f, white);
    f.circle(.323f, red, 0, 0, .003f);
    f.circle(.273f, white, 0, 0, .006f);
    const float dir = id.ends_with("l") ? -1.f : 1.f;
    f.rect(.066f, .248f, dark, -dir * .10f, -.067f, .009f);
    f.rect(.151f, .066f, dark, -dir * .06f, .083f, .009f);
    b.polygon(f.at(dir * .17f, .083f, .009f), f.at(-dir * .01f, .176f, .009f),
              f.at(-dir * .01f, -.012f, .009f), x, dark);
    f.stripe(-.222f, .222f, .222f, -.222f, .053f, red, .012f);
  } else if (id.starts_with("mph") && id.size() == 5) {
    plate(f, .67f, .84f, white);
    caption(f, "SPEED", .49f, .102f, .281f, dark, .003f);
    caption(f, "LIMIT", .49f, .102f, .131f, dark, .003f);
    caption(f, id.substr(3), .417f, .30f, -.16f, dark, .003f);
  } else if (id == "pedcross") {
    f.circle(.49f, yellow, 0, 0, 0, 4);
    f.circle(.047f, dark, .03f, .196f, .004f, 8);
    f.stripe(.01f, .124f, -.037f, -.035f, .09f, dark, .004f);
    f.stripe(-.04f, -.03f, -.15f, -.19f, .052f, dark, .004f);
    f.stripe(-.04f, -.03f, .106f, -.18f, .052f, dark, .004f);
    f.stripe(-.13f, .105f, .123f, .035f, .041f, dark, .005f);
  } else if (id == "towzone" || id == "towbus" || id == "park" ||
             id == "busstopgen" || id == "busonly" || id == "noredturn" ||
             id == "busandturn" || id == "leftonarrow") {
    const bool bus = id == "towbus" || id.starts_with("bus");
    const bool park = id == "park" || id == "towzone";
    const auto ink = park ? (id == "park" ? green : red) : bus ? blue : dark;
    plate(f, .575f, .745f, ink);
    f.rect(.536f, .698f, white, 0, 0, .003f);
    if (park) {
      caption(f, "P", .155f, .24f, .107f, ink, .006f);
      if (id == "towzone") {
        f.circle(.193f, red, 0, .107f, .005f);
        f.circle(.162f, white, 0, .107f, .0055f);
        f.stripe(-.123f, .23f, .123f, -.016f, .042f, red, .008f);
        caption(f, "TOW", .38f, .105f, -.199f, red, .006f);
      }
    } else if (bus) {
      caption(f, "BUS", .39f, .146f, .126f, ink, .006f);
      caption(f,
              id == "busonly"      ? "ONLY"
              : id == "busandturn" ? "TURN"
                                   : "STOP",
              .431f, .125f, -.113f, ink, .006f);
    } else if (id == "noredturn") {
      caption(f, "NO", .249f, .109f, .207f, ink, .006f);
      caption(f, "TURN", .42f, .109f, 0, ink, .006f);
      caption(f, "RED", .32f, .109f, -.207f, red, .006f);
    } else
      f.arrow(-1, 0, .22f, dark, .005f);
  }
}

void german_sign(Build &b, Name id) {
  const bool on_base = id.starts_with("kpfeil") || id == "kachtung";
  if (on_base) {
    b.box({0, .09f, 0}, {.49f, .22f, .48f}, stone);
    b.post(y * .18f, y * 1.23f, .041f, steel, 6);
    b.box(y * .513f, {.208f, .60f, .047f}, white);
    for (float h : {.29f, .50f, .71f})
      Face(b, y * h - z * .028f, -z)
          .stripe(-.092f, .036f, .092f, -.036f, .108f, red, 0);
  }
  const Face f(b, y * (on_base ? 1.075f : .285f) - z * .038f, -z);
  const auto back = [&](unsigned count, float offset, float radius) {
    Face(b, f.p + z * .025f, z).circle(radius, silver, 0, 0, 0, count, offset);
  };
  if (id == "stp")
    stop_plate(f);
  else if (id == "vfa" || id == "avorfahrt") {
    const float offset = (id == "vfa" ? -1.f : 1.f) * turn / 4;
    back(3, offset, .451f);
    f.circle(.451f, red, 0, 0, 0, 3, offset);
    f.circle(.322f, white, 0, 0, .004f, 3, offset);
    if (id == "avorfahrt") {
      f.rect(.043f, .244f, dark, 0, 0, .007f);
      f.rect(.198f, .03f, dark, 0, -.031f, .007f);
    }
  } else if (id == "vfs") {
    back(4, 0, .405f);
    f.circle(.405f, white, 0, 0, 0, 4);
    f.circle(.31f, yellow, 0, 0, .004f, 4);
  } else if (id == "dfv" || id == "vaf" || id.starts_with("ns") ||
             id.starts_with("np")) {
    back(16, 0, .313f);
    f.circle(.313f, red);
    if (id == "dfv")
      f.rect(.49f, .102f, white, 0, 0, .005f);
    else if (id == "vaf")
      f.circle(.237f, white, 0, 0, .005f);
    else {
      f.circle(.257f, blue, 0, 0, .004f);
      f.stripe(-.195f, .195f, .195f, -.195f, .054f, red, .007f);
      if (id.starts_with("ns"))
        f.stripe(-.195f, -.195f, .195f, .195f, .054f, red, .009f);
      if (id.ends_with("l") || id.ends_with("b"))
        Face(b, f.p + y * .146f, -z).arrow(-1, 0, .077f, white, .013f);
      if (id.ends_with("r") || id.ends_with("b"))
        Face(b, f.p - y * .146f, -z).arrow(1, 0, .077f, white, .013f);
    }
  } else if (id == "pl" || id == "pr" || id == "psl" || id == "psr" ||
             id == "p") {
    plate(f, .55f, .62f, white);
    f.rect(.508f, .58f, blue, 0, 0, .003f);
    caption(f, "P", .178f, .263f, .061f, white, .007f);
    Face(b, f.p - y * .175f, -z)
        .arrow(id.ends_with("l") ? -1.f : 1.f, 0, .111f, white, .007f);
  } else if (id == "owl" || id == "owr") {
    plate(f, .92f, .28f, white);
    f.rect(.884f, .245f, blue, 0, 0, .003f);
    const float dir = id.ends_with("l") ? -1.f : 1.f;
    f.rect(.60f, .087f, white, -dir * .055f, 0, .006f);
    b.polygon(f.at(dir * .417f, 0, .006f), f.at(dir * .21f, .099f, .006f),
              f.at(dir * .21f, -.099f, .006f), -z, white);
  } else if (id.starts_with("kpfeil") || id.starts_with("pfeil")) {
    back(16, 0, .30f);
    f.circle(.30f, white);
    f.circle(.28f, blue, 0, 0, .003f);
    const float dir = id.find('r') != Name::npos                   ? 1.f
                      : (id.ends_with("l") || id.ends_with("gla")) ? -1.f
                                                                   : 0;
    if (id.starts_with("kpfeil"))
      f.arrow(dir, -1, .215f, white, .007f);
    else {
      if (id.find('g') != Name::npos || dir == 0)
        f.arrow(0, 1, .217f, white, .007f);
      if (dir != 0)
        f.arrow(dir, 0, .203f, white, .009f);
    }
  } else if (id == "30z" || id == "30zb") {
    plate(f, .61f, .76f, white);
    f.circle(.224f, red, 0, .067f, .003f);
    f.circle(.179f, white, 0, .067f, .006f);
    caption(f, "30", .252f, .16f, .067f, dark, .009f);
    caption(f, "ZONE", .376f, .092f, -.245f, dark, .009f);
  } else if (id == "busfrei") {
    const Face aux(b, -z * .038f + y * .12f, -z);
    plate(aux, .54f, .225f, white);
    caption(aux, "BUS", .248f, .104f, 0, dark, .005f);
  }
}

void street_board(Build &b, const ModelInfo &info) {
  if (info.text_textures.empty())
    return;
  pole(b, 3.25f, silver, .04f);
  for (unsigned i = 0; i < std::min<std::size_t>(2, info.text_textures.size());
       ++i) {
    const auto n = i == 0 ? -z : x;
    const auto center = n * .071f + y * (3.07f - .27f * float(i));
    const Face f(b, center, n);
    plate(f, 1.74f, .225f, white);
    f.rect(1.70f, .194f, blue, 0, 0, .003f);
    const auto &t = info.text_textures[i];
    if (t.width > 0 && t.height > 0)
      f.label(i, 1.64f, .165f, 0, 0, .006f,
              std::min(1.f, 221.f / float(t.width)),
              std::min(1.f, 23.f / float(t.height)));
  }
}

void stop(Build &b, const ModelInfo &info, Name id) {
  if (id.starts_with("2_hst_mast_linienkarte")) {
    const Face f(b, {0, 0, .016f}, z);
    plate(f, .621f, .075f, white);
    f.rect(.115f, .069f, id.ends_with("nachtbus") ? blue : red, -.249f, 0,
           .003f);
    if (!info.text_textures.empty())
      f.label(0, .096f, .055f, -.249f, 0, .006f, .16f, .27f);
    if (info.text_textures.size() > 1)
      f.label(1, .477f, .056f, .058f, 0, .006f, 1, .27f);
    return;
  }
  if (id == "hst_mast_muelleimer") {
    b.post(-y * .38f, y * .02f, .134f, orange, 8);
    b.post(-y * .029f, y * .04f, .138f, iron, 8);
    b.post(y * .092f, y * .122f, .131f, steel, 8);
    b.box(-z * .115f - y * .06f, {.14f, .347f, .058f}, iron);
    return;
  }
  if (id == "hvv_fims_name") {
    const Face f(b, -z * .025f, -z);
    plate(f, 2.47f, .214f, iron);
    if (!info.text_textures.empty())
      f.label(0, 2.38f, .168f, 0, 0, .004f);
    return;
  }
  if (id.starts_with("hst_mast_lk109") || id.starts_with("hst_mast_lk688")) {
    for (float q : {-1.f, 1.f}) {
      const Face f(b, x * (q * .011f), x * q);
      f.rect(.53f, .141f, white);
      caption(f, id.substr(11, 3), .24f, .091f, 0, red, .006f);
    }
    return;
  }
  if (id == "hst_mast_1" || id == "hst_mast_2" || id == "hst_mast_nurschild" ||
      id == "2_hst_mast_nurausstieg" || id == "hst_mast_simple" ||
      id == "2_hst_mast_innovat" || id == "2_hst_mast_breitschrift_tarifzone" ||
      id == "2_hst_mast_engschrift_tarifzone") {
    pole(b, 3.18f, silver, .047f);
    b.box({0, 2.27f, 0}, {.644f, .478f, .068f}, iron);
    for (float dir : {-1.f, 1.f}) {
      const Face f(b, {0, 2.807f, dir * .084f}, z * dir);
      plate(f, .654f, .609f, white);
      f.circle(.187f, green, 0, .070f, .003f);
      f.circle(.159f, yellow, 0, .070f, .006f);
      caption(f, "H", .182f, .204f, .070f, green, .009f);
      if (!info.text_textures.empty())
        f.label(0, .598f, .102f, 0, -.183f, .009f, 1, .31f);
      if (info.text_textures.size() > 1)
        f.label(1, .56f, .042f, 0, -.266f, .009f, 1, .35f);
      const Face sheet(b, {0, 1.29f, dir * .074f}, z * dir);
      plate(sheet, .41f, .49f, white);
      sheet.rect(.38f, .052f, red, 0, .201f, .006f);
      for (int i = 0; i < 8; ++i)
        sheet.rect(.35f, .009f, steel, 0, .14f - .042f * float(i), .006f);
    }
  }
}

void shelter(Build &b, const ModelInfo &info, bool chicago) {
  const float half = chicago ? 2.36f : 1.82f;
  const auto u = chicago ? z : x, v = chicago ? -x : z;
  auto section = [&](float w, float h, float d) {
    return chicago ? Point3{d, h, w} : Point3{w, h, d};
  };
  const float height = chicago ? 2.62f : 2.41f;
  for (float side : {-1.f, 1.f}) {
    const auto frame = u * (side * half);
    b.post(frame + v * .69f - y * .124f, frame + v * .69f + y * height, .052f,
           iron, 6);
    b.post(frame - v * .56f - y * .124f, frame - v * .56f + y * height, .052f,
           iron, 6);
    b.panel(frame + y * 1.29f + v * .065f, v * .622f, y * .974f, u * side,
            glass);
    b.post(frame + y * .332f - v * .56f, frame + y * .332f + v * .69f, .031f,
           iron, 6);
    b.post(u * (side * 1.03f) - v * .31f,
           u * (side * 1.03f) - v * .31f + y * .48f, .052f, steel, 6);
  }
  b.panel(y * 1.29f - v * .56f, u * half, y * .978f, v, glass);
  b.box(y * height, section(2 * half + .22f, .143f, 1.74f), iron);
  b.box(y * (height - .089f), section(1.51f, .04f, .173f), lamp);
  b.box(y * .493f - v * .31f, section(2.55f, .081f, .412f), timber);
  b.box(y * .81f - v * .475f, section(2.55f, .294f, .064f), timber);
  if (!info.text_textures.empty()) {
    const Face f(b, y * (height - .162f) + v * .721f, v);
    plate(f, 2.29f, .221f, dark);
    f.label(0, 2.14f, .182f, 0, 0, .008f, 1, chicago ? .146f : 1.f);
  }
}

void tree_grate(Build &b, Name id) {
  const float half = id == "baumfusslang" ? 1.61f : .59f;
  for (float side : {-1.f, 1.f}) {
    b.box(x * (side * .489f), {.175f, .036f, half * 2}, iron);
    b.box(z * (side * (half - .087f)), {.803f, .035f, .175f}, iron);
    for (int k = 0; k < 4; ++k)
      b.box(x * (.413f * side) + z * (float(k) - 1.5f) * (half * .424f),
            {.164f, .041f, .037f}, steel);
  }
}

void furniture(Build &b, Name id) {
  if (id == "obj_treesocket" || id == "baumfuss1" || id == "baumfusslang")
    tree_grate(b, id);
  else if (id == "obj_hydrant") {
    b.post(-y * .105f, y * .141f, .166f, iron, 8);
    b.post(y * .117f, y * .755f, .116f, red, 8);
    b.post(y * .724f, y * .767f, .156f, red, 8);
    b.post(y * .769f, y * .837f, .131f, red, 8);
    b.post(y * .831f, y * .89f, .052f, iron, 6);
    b.post(y * .533f - x * .209f, y * .533f + x * .209f, .084f, red, 8);
    for (float d : {-1.f, 1.f})
      b.post(y * .533f + x * (d * .201f), y * .533f + x * (d * .249f), .098f,
             iron, 6);
  } else if (id == "obj_trashbin" || id == "msrg") {
    b.post(-y * .104f, y * .97f, .284f, id == "msrg" ? orange : iron, 10);
    b.post(y * .84f, y * .99f, .298f, dark, 10);
    b.post(y * .97f, y * 1.05f, .296f, steel, 10);
    b.post(y * 1.05f, y * 1.063f, .193f, dark, 10);
  } else if (id == "obj_trashbox" || id == "glascontainer") {
    b.box(y * .64f, {1.42f, 1.176f, .93f}, green);
    b.box(y * 1.25f, {1.47f, .102f, .962f}, iron);
    b.box(y * .74f + z * .472f, {.45f, .28f, .023f}, white);
  } else if (id.starts_with("obj_mailbox_")) {
    const auto color = id.ends_with("blue") ? blue : green;
    for (float d : {-1.f, 1.f})
      b.box(y * .17f + z * (d * .219f), {.441f, .51f, .068f}, iron);
    b.box(y * .737f, {.486f, .834f, .531f}, color);
    b.post(y * 1.09f - z * .263f, y * 1.09f + z * .263f, .244f, color, 10);
    b.box(y * 1.067f + x * .247f, {.049f, .128f, .383f}, dark);
    b.box(y * .755f + x * .245f, {.009f, .144f, .254f}, silver);
  } else if (id == "obj_crashbarrel" || id.starts_with("obj_cone")) {
    const bool barrel = id == "obj_crashbarrel";
    b.box(y * .041f, {.54f, .096f, .54f}, dark);
    for (int i = 0; i < 4; ++i) {
      const float h = .082f + .184f * float(i);
      b.post(y * h, y * (h + .184f), barrel ? .239f : .182f - .043f * float(i),
             i == 1 || i == 3 ? white : orange, 8);
    }
  } else if (id == "obj_flowers") {
    b.post(-y * .066f, y * .374f, .371f, stone, 8);
    b.post(y * .366f, y * .429f, .41f, iron, 8);
    b.post(y * .421f, y * .584f, .367f, green, 8);
    for (int i = 0; i < 6; ++i) {
      const float a = turn * float(i) / 6;
      b.box({.28f * std::cos(a), .599f, .28f * std::sin(a)},
            {.102f, .073f, .096f}, i % 2 ? red : yellow);
    }
  } else if (id == "apke") {
    b.post(-y * .20f, y * .834f, .058f, iron, 7);
    b.post(y * .685f, y * .749f, .062f, white, 7);
    b.post(y * .824f, y * .874f, .074f, steel, 7);
  } else if (id == "abse" || id == "abue" || id == "assz" || id == "asse" ||
             id == "adsz" || id == "adse") {
    const bool single = id == "assz" || id == "asse";
    const float h = id == "abse" ? .53f : id == "abue" ? .79f : .949f;
    const float a = single ? 0.f : -.56f, d = single ? 1.96f : .56f;
    for (float pos : {a, d}) {
      if (pos == d && single)
        continue;
      b.post(x * pos - y * .147f, x * pos + y * h, .031f, steel, 6);
    }
    b.post(x * a + y * h, x * d + y * h, .031f, steel, 6);
    if (id.ends_with('z'))
      b.post(x * a + y * (h * .49f), x * d + y * (h * .49f), .023f, steel, 6);
  } else if (id.starts_with("stromkasten")) {
    b.box(y * .487f, {1.036f, 1.03f, .374f}, silver);
    b.box(y * 1.026f, {1.063f, .071f, .408f}, steel);
    b.box(y * .57f - z * .189f, {.02f, .79f, .025f}, iron);
    for (int i = 0; i < 4; ++i)
      b.box(y * (.218f + .039f * float(i)) - z * .193f, {.413f, .014f, .016f},
            steel);
  } else if (id.starts_with("litfass_")) {
    b.post(-y * .181f, y * .286f, .599f, iron, 12);
    b.post(y * .281f, y * 2.74f, .534f, white, 12);
    b.post(y * .627f, y * 1.087f, .545f, blue, 12);
    b.post(y * 2.216f, y * 2.48f, .544f, red, 12);
    b.post(y * 2.736f, y * 2.925f, .623f, iron, 12);
  } else if (id.starts_with("holzpoller")) {
    const int count = id.ends_with("10") ? 10 : id.ends_with("5") ? 5 : 1;
    for (int i = 0; i < count; ++i) {
      const auto p = x * (float(i) * 1.63f);
      b.post(p - y * .165f, p + y * .722f, .079f, timber, 6);
      b.post(p + y * .585f, p + y * .646f, .083f, white, 6);
    }
  }
}

void route_plate(Build &b, const ModelInfo &info, Name id) {
  if (id.starts_with("busstop_sign_")) {
    if (id.size() < 16)
      return;
    const Face f(b, {.053f, 2.30f, 0}, x);
    plate(f, .621f, .837f, blue);
    f.rect(.588f, .378f, white, 0, -.194f, .006f);
    caption(f, "BUS", .402f, .157f, .204f, white, .009f);
    caption(f, id.substr(13, 3), .42f, .192f, -.195f, blue, .009f);
    return;
  }
  if (id == "sign_hwy_exit_arrow") {
    const Face f(b, x * .053f, x);
    plate(f, 1.31f, 1.74f, green);
    f.arrow(1, 1, .585f, white, .006f);
    return;
  }
  if (info.text_textures.empty())
    return;
  const bool small = id == "sign_hwy_street";
  const float width = small ? 3.70f : 5.15f, height = small ? 1.12f : 2.29f;
  const Face f(b, x * .053f, x);
  plate(f, width, height, white);
  f.rect(width - .092f, height - .092f, green, 0, 0, .006f);
  f.label(0, width - .28f, small ? .97f : 1.05f, 0, small ? 0 : .415f, .016f, 1,
          .45f);
  if (!small) {
    caption(f, "EXIT", 1.142f, .313f, -.51f, white, .015f);
    Face(b, f.at(1.43f, -.55f, 0), x).arrow(1, 1, .441f, white, .014f);
  }
}

// Original background blocks. The supported variants have repeated
// placements with a stable centre-height cluster and generous lane clearance.
// Widths are conservative estimates, not footprints of individual landmarks.
void background(Build &b, Name id) {
  static constexpr struct Profile {
    Name id;
    float center, depth_below, width, depth;
  } profiles[] = {{"houses_small_1", 3.9f, 4.5f, 12.7f, 9.8f},
                  {"houses_small_2", 3.5f, 4.4f, 10.2f, 9.4f},
                  {"houses_small_3", 4.7f, 5.1f, 15.5f, 9.4f},
                  {"houses_small_4", 5.8f, 6.4f, 16.2f, 9.5f},
                  {"houses_small_5", 7.4f, 8.0f, 12.9f, 8.4f},
                  {"houses_small_7", 9.f, 9.6f, 19.7f, 11.9f},
                  {"houses_mid_1", 72.5f, 75.f, 33.f, 26.f},
                  {"houses_mid_2", 33.5f, 36.f, 29.f, 23.f},
                  {"houses_mid_3", 56.6f, 57.5f, 31.f, 24.f},
                  {"houses_mid_4", 41.5f, 42.5f, 36.f, 27.f},
                  {"ads_background1", 10.3f, 11.f, 18.2f, 10.7f},
                  {"ads_background1_hell", 10.3f, 12.f, 15.f, 9.f},
                  {"ans_background1", 7.f, 7.8f, 20.f, 11.f},
                  {"ans_background2", 7.2f, 13.7f, 10.5f, 7.1f},
                  {"ars_background1", 9.f, 9.7f, 17.5f, 10.5f},
                  {"htw_background1", 13.f, 14.7f, 22.f, 12.8f},
                  {"lpf_background1", 9.8f, 10.9f, 17.f, 10.8f},
                  {"mba_background1", 9.7f, 11.5f, 15.f, 9.2f},
                  {"rhm_background3", 12.8f, 22.f, 22.f, 12.8f},
                  {"wis_background1", 6.4f, 7.2f, 17.4f, 10.f}};
  const auto entry = std::find_if(std::begin(profiles), std::end(profiles),
                                  [&](auto &p) { return p.id == id; });
  if (entry == std::end(profiles))
    return;
  const auto [name, h, foot, w, d] = *entry;
  unsigned seed = 7;
  for (const char c : name)
    seed = seed * 37u + static_cast<unsigned char>(c);
  constexpr Color palette[]{0xa49e8e, 0xbab6a3, 0xb5987c,
                            0xb5a69b, 0xa87d68, 0xb4b1a1};
  const auto wall = palette[seed % std::size(palette)];
  const bool tower = h > 20;
  const int rows =
      std::max(2, int(std::floor(2 * h / (tower ? 3.85f : 3.18f))));
  const float step = 2 * h / float(rows);
  b.box(y * ((h - foot) * .5f), {w, h + foot, d}, wall);
  b.box(y * h, {w + .215f, .36f, d + .215f}, stone);
  b.box(y * (h + .67f), {w * .49f, 1.27f, d * .56f}, iron);
  b.box(y * (h + 1.34f), {w * .501f, .14f, d * .58f}, steel);
  for (const auto n : {x, -x, z, -z}) {
    const bool side = std::abs(n.x) > .5f;
    const float span = side ? d : w;
    const Face f(b, n * ((side ? w : d) * .5f + .03f), n);
    const auto columns = std::clamp(int(span / (tower ? 4.1f : 2.65f)), 3, 8);
    const float gap = span / float(columns);
    if (tower)
      for (int i = 1; i < columns; ++i)
        f.rect(.153f, 2 * h, steel, gap * float(i) - span * .5f, 0, .013f);
    for (int i = 0; i < rows; ++i) {
      const auto level = -h + step * (float(i) + .51f);
      if (!tower)
        f.rect(span, .117f, stone, 0, level - step * .43f, .007f);
      for (int j = 0; j < columns; ++j) {
        const auto a = gap * (float(j) + .5f) - span * .5f;
        const auto lit =
            ((seed + unsigned(i) * 7u + unsigned(j) * 11u) % 5u) < 2u;
        const auto c = lit ? window : 0x445765u;
        if (!side && i == 0 && j == columns / 2) {
          f.rect(gap * .71f, step * .84f, iron, a, level - step * .091f, .008f);
          f.rect(gap * .56f, step * .57f, window, a, level - .131f, .012f);
        } else {
          f.rect(gap * (tower ? .82f : .65f), step * (tower ? .69f : .54f), c,
                 a, level, .009f);
          if (!tower)
            f.rect(.079f, step * .55f, silver, a, level, .014f);
        }
      }
    }
  }
}

} // namespace

std::shared_ptr<const Mesh> street_standin(const ModelInfo &info, Name id) {
  if (info.groups.empty())
    return {};
  const auto group = key(info.groups.front());
  const auto kind = info.groups.size() > 1 ? key(info.groups[1]) : "";
  Build b;
  if (group == "dbc objects") {
    if (id.starts_with("obj_tl_"))
      play_signals(b, info, id);
    else if (id.starts_with("obj_streetlight_") || id == "obj_light_depot")
      road_light(b, info, id);
    else if (id.starts_with("obj_pole_") || id.starts_with("obj_att_rod_"))
      support(b, id);
    else if (id.starts_with("sign_street_"))
      american_sign(b, info, id.substr(12));
    else if (id.starts_with("busstop_sign_") || id.starts_with("sign_hwy_"))
      route_plate(b, info, id);
    else if (id == "busstop_hut" || id == "navy_bushut")
      shelter(b, info, true);
    else
      furniture(b, id);
  } else if (group == "objekte") {
    if (kind == "ampeln")
      play_signals(b, info, id);
    else if (kind == "laternen" && id == "lhp1")
      pole(b, 8.26f);
    else if (kind == "laternen")
      road_light(b, info, id);
    else if (kind == "masten" || id == "strsgnpn")
      support(b, id);
    else if (kind == "verkehrsschilder" && id.starts_with("strsgn"))
      german_sign(b, id.substr(6));
    else if (kind == "strassenschilder" && id.starts_with("2_strsgn"))
      street_board(b, info);
    else if (id.starts_with("hst_wartehaeuschen"))
      shelter(b, info, false);
    else if (kind == "haltestellen")
      stop(b, info, id);
    else
      furniture(b, id);
  } else if (group == "dbc buildings" || group == "gebaeude109" ||
             group == "gebaeude688") {
    background(b, id);
  } else if (group == "hvv") {
    if (id.starts_with("hvv_hst_unterstand"))
      shelter(b, info, false);
    else
      stop(b, info, id);
  }
  return b.finish();
}

} // namespace openbus::assets::detail
