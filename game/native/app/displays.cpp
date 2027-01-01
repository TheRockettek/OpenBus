#include "displays.hpp"
#include "log.hpp"
#include "platform/platform.hpp"

#include <algorithm>
#include <stdexcept>

namespace openbus::app {
namespace {
bool valid_text_size(const assets::TextTexture &spec) {
  return spec.width >= 1 && spec.height >= 1 && spec.width <= 16384 &&
         spec.height <= 16384 &&
         std::int64_t(spec.width) * spec.height <= 16777216;
}
struct Row {
  std::vector<assets::Glyph> glyphs;
  int width = 0;
};
int snap(int position, int grid) {
  return grid > 1 ? static_cast<int>(std::round(double(position) / grid)) * grid
                  : position;
}
// The legacy Hanover front and number-only boards share a horizontal
// 675 x 136 texture. The newer atlas has separate vertically stacked
// front, side and rear boards. Copy the front and rear UV regions into
// the legacy slots, retaining the original dots and alpha coverage.
std::shared_ptr<Image> legacy_hanover(const Image &source) {
  if (source.width != 512 || source.height != 512 ||
      source.rgba.size() != 512u * 512u * 4u)
    return {};
  auto image = std::make_shared<Image>();
  image->width = 675;
  image->height = 136;
  image->rgba.resize(675u * 136u * 4u, 0);
  for (std::size_t i = 3; i < image->rgba.size(); i += 4)
    image->rgba[i] = 255;
  struct Panel {
    int x, y, w, h;
  };
  const auto copy = [&](Panel from, Panel to) {
    for (int y = 0; y < to.h; ++y)
      for (int x = 0; x < to.w; ++x) {
        const int sx = from.x + (2 * x + 1) * from.w / (2 * to.w);
        const int sy = from.y + (2 * y + 1) * from.h / (2 * to.h);
        const auto src = 4u * (static_cast<std::size_t>(sy) * 512u +
                               static_cast<std::size_t>(sx));
        const auto dst = 4u * (static_cast<std::size_t>(to.y + y) * 675u +
                               static_cast<std::size_t>(to.x + x));
        std::copy_n(source.rgba.data() + src, 4, image->rgba.data() + dst);
      }
  };
  // Pixel bounds are derived from the authored front and rear mesh UVs.
  copy({17, 17, 389, 101}, {20, 18, 386, 99});
  copy({20, 268, 228, 144}, {443, 16, 216, 108});
  return image;
}
} // namespace

std::shared_ptr<Image> text_image(assets::Library &lib,
                                  const assets::TextTexture &spec,
                                  const Text &text) {
  if (!valid_text_size(spec))
    throw std::runtime_error("invalid text texture size");
  auto image = std::make_shared<Image>();
  image->width = spec.width;
  image->height = spec.height;
  image->rgba.resize(std::size_t(spec.width) * std::size_t(spec.height) * 4);
  if (text.empty())
    return image;
  std::vector<Row> rows(1);
  int h = 0;
  for (char16_t ch : std::u16string_view(text).substr(0, 16384)) {
    if (ch == u'@' || ch == u'\n') {
      rows.emplace_back();
      continue;
    }
    if (ch == u'\r')
      continue;
    auto glyph = lib.glyph(spec.font, ch);
    if (!glyph)
      glyph = lib.glyph(spec.font, u' ');
    if (!glyph)
      continue;
    auto &row = rows.back();
    h = std::max(glyph->height, h);
    row.width += std::clamp(glyph->advance, -8192, 8192);
    row.glyphs.push_back(std::move(*glyph));
  }
  if (h == 0)
    return image;
  if (spec.minimum_width > 0) {
    int natural = 0;
    for (const auto &row : rows)
      natural = std::max(natural, row.width);
    image->width = std::clamp(
        natural + h / 2, std::min(spec.minimum_width, spec.width), spec.width);
    image->rgba.resize(std::size_t(image->width) * std::size_t(image->height) *
                       4);
  }
  if (!spec.full_color) {
    // Straight-alpha sampling needs the ink color on both sides of the
    // contour. Transparent black would darken filtered edges a second time.
    std::array<std::uint8_t, 3> tint{};
    for (std::size_t k = 0; k < 3; ++k)
      tint[k] = static_cast<std::uint8_t>(std::clamp(spec.rgb[k], 0, 255));
    for (std::size_t i = 0; i < image->rgba.size(); i += 4)
      std::copy(tint.begin(), tint.end(), image->rgba.data() + i);
  }
  int y = (spec.height - static_cast<int>(rows.size()) * h) / 2;
  for (auto &row : rows) {
    const auto &glyphs = row.glyphs;
    if (!glyphs.empty()) {
      const int spacing = glyphs.back().advance - glyphs.back().width;
      const int available = image->width - row.width + spacing;
      int x = available / 2;
      if (spec.orientation == 1)
        x = 0;
      else if (spec.orientation == 2)
        x = available;
      else if (spec.orientation >= 3)
        x = (available - spacing + (spec.orientation == 5 ? 1 : 0)) / 2;
      x = snap(x, std::clamp(spec.grid, 1, image->width));
      for (const auto &g : glyphs) {
        const auto &src = *g.atlas;
        for (int j = std::max(0, -y); j < g.height && y + j < spec.height; ++j)
          for (int i = std::max(0, -x); i < g.width && x + i < image->width;
               ++i) {
            const auto from =
                4 * (std::size_t(g.y + j) * std::size_t(src.width) +
                     std::size_t(g.x + i));
            const auto to =
                4 * (std::size_t(y + j) * std::size_t(image->width) +
                     std::size_t(x + i));
            const auto a = src.rgba[from + 3];
            if (!a)
              continue;
            if (spec.full_color)
              std::copy_n(src.rgba.data() + from, 3, image->rgba.data() + to);
            image->rgba[to + 3] = a;
          }
        x += std::clamp(g.advance, -8192, 8192);
      }
    }
    y += h;
  }
  return image;
}

void Displays::next_frame() {
  if (++frame % 60 != 0)
    return;
  const auto idle = [this](const auto &it) {
    return frame - it.second.generation > 180;
  };
  std::erase_if(slots, idle);
  for (auto &[source, files] : textures)
    std::erase_if(files, idle);
  std::erase_if(textures, [](const auto &it) { return it.second.empty(); });
}

// The same free texture can drive many surfaces of one vehicle. Validate the
// source on the first lookup and keep the result scoped to that installed
// model. Script changes select another entry, including for missing files.
const std::filesystem::path &
Displays::texture(const std::filesystem::path &source, const Text &name) {
  auto &files = textures[source];
  auto it = files.find(name);
  if (it == files.end()) {
    auto path = assets.texture(source, platform::path(to_utf8(name)));
    it = files.emplace(name, Resolved{std::move(path), frame}).first;
  }
  it->second.generation = frame;
  return it->second.path;
}

std::filesystem::path
Displays::hanover_texture(render::Frame &f, const std::filesystem::path &base,
                          const std::filesystem::path &source) {
  if (base.empty() || !std::ranges::any_of(source, [](const auto &part) {
        return key(platform::utf8(part)) == "hanover_orange_full";
      }))
    return source;
  try {
    auto [layout, fresh] = legacy_hanover_layouts.try_emplace(base);
    if (fresh) {
      const auto dimensions = assets.image(base);
      layout->second =
          dimensions && dimensions->width == 675 && dimensions->height == 136;
    }
    if (!layout->second)
      return source;
    // Every bus showing the same destination can share these immutable
    // pixels. The source is canonical and belongs to this asset library.
    const auto name = platform::path(":hanover") / source.relative_path();
    auto &slot = slots[name];
    if (!slot.image) {
      const auto original = assets.image(source);
      if (!original)
        return source;
      auto converted = legacy_hanover(*original);
      if (!converted)
        return source;
      slot.image = std::move(converted);
    }
    slot.generation = frame;
    f.images[name] = slot.image;
    return name;
  } catch (const std::exception &) {
    // Leave unresolved or invalid source artwork to ordinary asset diagnostics.
    return source;
  }
}

void Displays::apply(render::Frame &f, render::Draw &draw,
                     const assets::ModelInfo &model, const std::string &id,
                     const std::unordered_map<std::string, Text> &strings,
                     std::span<const std::shared_ptr<const Image>> scripts) {
  auto lookup = [&](const std::string &name) -> const Text & {
    static const Text empty;
    auto it = strings.find(key(name));
    return it == strings.end() ? empty : it->second;
  };
  const auto bind_script = [&](int index, auto &&target) {
    if (index < 0 || static_cast<std::size_t>(index) >= scripts.size())
      return;
    if (auto image = scripts[static_cast<std::size_t>(index)]) {
      auto &texture = target();
      texture = ":script/" + id + "/" + std::to_string(index);
      f.images[texture] = std::move(image);
    }
  };
  for (std::size_t i = 0; i < draw.bindings.size(); ++i) {
    auto &b = draw.bindings[i];
    // Light maps and alpha-only scripts leave the shared paint untouched.
    const auto edit = [&]() -> Material & {
      if (draw.overrides.empty())
        draw.overrides = draw.mesh->materials;
      return draw.overrides.at(i);
    };
    if (!b.texture_variable.empty()) {
      const auto &file = lookup(b.texture_variable);
      if (!file.empty()) {
        const auto &path = texture(model.source, file);
        if (!path.empty()) {
          const auto resolved =
              b.texture_variable.starts_with("rollband_tex_")
                  ? hanover_texture(f, draw.material(i).texture, path)
                  : path;
          edit().texture = resolved;
        }
      }
    }
    if (!b.light_texture_variable.empty()) {
      const auto &file = lookup(b.light_texture_variable);
      if (!file.empty()) {
        const auto &path = texture(model.source, file);
        if (!path.empty())
          b.light_map = path;
      }
    }
    bind_script(b.script_alpha_index,
                [&]() -> auto & { return b.transparency; });
    if (b.text_index >= 0 &&
        static_cast<std::size_t>(b.text_index) < model.text_textures.size()) {
      const auto &spec =
          model.text_textures[static_cast<std::size_t>(b.text_index)];
      if (!valid_text_size(spec)) {
        if (invalid_sizes.emplace(model.source, b.text_index).second)
          log::write(log::Level::Warn, "display",
                     platform::utf8(model.source) +
                         ": invalid text texture size for " + spec.variable +
                         " (" + std::to_string(spec.width) + " x " +
                         std::to_string(spec.height) + ")");
        bind_script(b.script_index, [&]() -> auto & { return edit().texture; });
        continue;
      }
      const auto &value = lookup(spec.variable);
      auto &m = edit();
      m.texture = ":text/" + id + "/" + std::to_string(b.text_index);
      // An explicit alpha map can expose RGB outside the glyph.
      // Keep a separate black-backed variant for that material.
      const bool mask = !b.transparency.empty() && !spec.full_color;
      if (mask)
        m.texture += "-mask";
      auto &cached = slots[m.texture];
      if (!cached.image || cached.value != value) {
        auto image = text_image(assets, spec, value);
        if (mask)
          for (std::size_t k = 0; k < image->rgba.size(); k += 4)
            if (!image->rgba[k + 3])
              std::fill_n(image->rgba.data() + k, 3, 0);
        cached.image = std::move(image);
        cached.value = value;
      }
      cached.generation = frame;
      f.images[m.texture] = cached.image;
      if (!m.blend)
        m.alpha_test = true;
    }
    bind_script(b.script_index, [&]() -> auto & { return edit().texture; });
  }
}
} // namespace openbus::app
