#include "detail.hpp"

#include <charconv>
#include <sstream>

namespace openbus::assets::detail {

struct FontIndex {
  struct Face {
    fs::path folder;
    std::string color, alpha;
    std::unordered_map<char16_t, Glyph> glyphs;
    std::shared_ptr<const Image> atlas;
    bool attempted = false;
  };
  std::unordered_map<std::string, Face> faces;
  std::mutex mutex;
  std::once_flag indexed;
};

namespace {

int number(const std::string &s, bool coordinate = false) {
  const auto token = trim(s);
  int result = 0;
  const auto [end, ec] =
      std::from_chars(token.data(), token.data() + token.size(), result);
  if (ec != std::errc{} || end != token.data() + token.size())
    throw std::runtime_error("invalid OFT metric");
  if (result < -16384 || result > 16384) {
    if (coordinate)
      return -1; // Skip this glyph without losing later characters.
    throw std::runtime_error("invalid OFT metric");
  }
  return result;
}

void parse_font(FontIndex &index, const fs::path &file) {
  std::istringstream input(read_text(file));
  auto argument = [&]() {
    std::string line;
    if (!std::getline(input, line))
      throw std::runtime_error("truncated OFT");
    if (line.ends_with('\r'))
      line.pop_back();
    return line;
  };
  std::string tag;
  FontIndex::Face *face = nullptr;
  int height = 0, gap = 0;
  while (std::getline(input, tag)) {
    if (!tag.starts_with('['))
      continue;
    tag = key(trim(tag));
    if (tag == "[newfont]") {
      const auto name = key(trim(argument()));
      FontIndex::Face next;
      next.folder = file.parent_path();
      next.color = trim(argument());
      next.alpha = trim(argument());
      height = number(argument());
      gap = number(argument());
      if (name.empty() || height <= 0)
        throw std::runtime_error("invalid OFT header");
      auto [it, fresh] = index.faces.emplace(name, std::move(next));
      face = fresh ? &it->second : nullptr;
    } else if (tag == "[char]" && face) {
      const auto name =
          from_utf8(argument()); // A single space is a valid glyph.
      const int x = number(argument(), true), right = number(argument(), true),
                y = number(argument(), true);
      // Several matrix fonts use a reversed one- or two-pixel span
      // as a negative advance control, with no ink of its own.
      if (name.empty() || x < 0 || right < 0 || right + 2 < x || y < 0)
        continue;
      face->glyphs.try_emplace(
          name.front(),
          Glyph{{}, x, y, std::max(right - x, 0), height, right - x + gap});
    }
  }
}

void scan_fonts(FontIndex &index, Cache &cache) {
  const auto folder = cache.content.find("Fonts");
  if (folder.empty())
    return;
  std::vector<fs::path> files;
  std::error_code ec;
  for (fs::directory_iterator it(folder, ec);
       !ec && it != fs::directory_iterator{}; it.increment(ec)) {
    if (key(it->path().extension().string()) != ".oft")
      continue;
    const auto path = cache.content.find(it->path());
    if (!path.empty() && fs::is_regular_file(path, ec))
      files.push_back(path);
  }
  std::sort(files.begin(), files.end());
  for (const auto &path : files) {
    try {
      parse_font(index, path);
    } catch (const std::exception &e) {
      cache.warn(path.string() + ": " + e.what());
    }
  }
}

std::shared_ptr<const Image> load_atlas(FontIndex::Face &face, Cache &cache,
                                        Library &library) {
  const auto color_path = cache.content.find(face.folder, face.color);
  if (face.alpha.empty())
    return library.image(cache.content.require(face.folder, face.color));
  const auto mask =
      library.image(cache.content.require(face.folder, face.alpha));
  const auto color = color_path.empty() ? nullptr : library.image(color_path);
  if (!color)
    cache.warn("Missing OFT color " + face.color + ", using white with " +
               face.alpha);
  // Glyph coordinates address the mask. Some display fonts pair a small
  // constant color swatch with a much larger mask (IBIS and LCD).
  auto atlas = std::make_shared<Image>();
  atlas->width = mask->width;
  atlas->height = mask->height;
  // A few last rows run beyond the image by less than a glyph height.
  // Preserve baseline and advance. Allocate transparent padding once.
  for (const auto &[ch, g] : face.glyphs) {
    const int bottom = g.y + g.height, right = g.x + g.width;
    if (g.y < mask->height && bottom <= mask->height + 64 && bottom <= 16384 &&
        right <= mask->width && g.x < mask->width)
      atlas->height = std::max(atlas->height, bottom);
    if (ch == u' ' && g.x < mask->width && right <= mask->width + 64 &&
        right <= 16384 && bottom <= mask->height)
      atlas->width = std::max(atlas->width, right);
  }
  if (atlas->width * atlas->height > 64 * 1024 * 1024) {
    atlas->width = mask->width;
    atlas->height = mask->height;
  }
  atlas->rgba.resize(static_cast<std::size_t>(atlas->width * atlas->height) *
                     4);
  for (int y = 0; y < mask->height; ++y) {
    const auto row = color ? std::min(y, color->height - 1) * color->width : 0;
    for (int x = 0; x < mask->width; ++x) {
      const auto dst = 4 * static_cast<std::size_t>(y * atlas->width + x);
      if (color) {
        const auto src = 4 * (row + std::min(x, color->width - 1));
        std::copy_n(color->rgba.data() + src, 3, atlas->rgba.data() + dst);
      } else
        std::fill_n(atlas->rgba.data() + dst, 3, 255);
      atlas->rgba[dst + 3] =
          mask->rgba[4 * static_cast<std::size_t>(y * mask->width + x)];
    }
  }
  return atlas;
}

} // namespace

std::optional<Glyph> find_glyph(Cache &cache, Library &library,
                                std::string_view name, char16_t character) {
  std::shared_ptr<FontIndex> index;
  {
    std::lock_guard lock(cache.mutex);
    if (!cache.fonts)
      cache.fonts = std::make_shared<FontIndex>();
    index = cache.fonts;
  }
  std::call_once(index->indexed, [&] { scan_fonts(*index, cache); });
  std::lock_guard lock(index->mutex);
  const auto it = index->faces.find(key(name));
  if (it == index->faces.end())
    return {};
  auto &face = it->second;
  const auto found = face.glyphs.find(character);
  if (found == face.glyphs.end())
    return {};
  if (!face.attempted) {
    face.attempted = true;
    try {
      face.atlas = load_atlas(face, cache, library);
    } catch (const std::exception &e) {
      cache.warn(std::string(name) + ": " + e.what());
    }
  }
  if (!face.atlas)
    return {};
  auto glyph = found->second;
  if (glyph.x + glyph.width > face.atlas->width ||
      glyph.y + glyph.height > face.atlas->height)
    return {};
  glyph.atlas = face.atlas;
  return glyph;
}

} // namespace openbus::assets::detail
