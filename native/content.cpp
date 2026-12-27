#include "content.hpp"
#include "omsi.hpp"

#include <algorithm>
#include <mutex>
#include <stdexcept>
#include <unordered_map>

namespace openbus {
namespace fs = std::filesystem;
namespace {
bool within(const fs::path &root, const fs::path &candidate) {
  return std::mismatch(root.begin(), root.end(), candidate.begin(),
                       candidate.end())
             .first == root.end();
}

// Use a deterministic subset of Windows case matching covering the Western
// European game data. Exact spellings always win, even in ambiguous folders.
std::string folded(const fs::path &name) {
  auto s = name.string();
  if (std::all_of(s.begin(), s.end(), [](unsigned char c) { return c < 128; }))
    return key(s);
  try {
    auto u = from_utf8(s);
    for (auto &c : u) {
      if ((c >= u'A' && c <= u'Z') || (c >= 0xc0 && c <= 0xde && c != 0xd7))
        c += 32;
      else if (c == 0x178)
        c = 0xff;
      else if (c == 0x152 || c == 0x160 || c == 0x17d)
        ++c;
    }
    return to_utf8(u);
  } catch (const std::invalid_argument &) {
    return key(s);
  }
}
} // namespace

struct Content::Data {
  fs::path root;
  std::mutex mutex;
  using Directory = std::unordered_map<std::string, fs::path>;
  std::unordered_map<fs::path, Directory> index;

  fs::path match(const fs::path &dir, const fs::path &name) {
    std::lock_guard guard(mutex);
    auto [it, fresh] = index.try_emplace(dir);
    if (fresh) {
      std::error_code ec;
      for (fs::directory_iterator p(dir, ec);
           !ec && p != fs::directory_iterator{}; p.increment(ec)) {
        const auto item = p->path().filename();
        auto [found, unique] = it->second.emplace(folded(item), item);
        if (!unique)
          found->second.clear();
      }
      if (ec) {
        index.erase(it);
        return {};
      }
    }
    const auto found = it->second.find(folded(name));
    return found == it->second.end() ? fs::path{} : found->second;
  }
};

Content::Content(const Path &game) : data(std::make_shared<Data>()) {
  data->root = fs::canonical(game);
  if (!fs::is_directory(data->root))
    throw std::runtime_error("content directory required: " + game.string());
}
const fs::path &Content::root() const { return data->root; }
fs::path Content::find(const Path &name) const { return find(root(), name); }

fs::path Content::find(const Path &directory, const Path &name) const {
  auto raw = name.string();
  if (raw.empty() || raw.find(':') != std::string::npos ||
      raw.find('\0') != std::string::npos)
    return {};
  std::replace(raw.begin(), raw.end(), '\\', '/');
  const auto base = directory.is_absolute() ? directory : root() / directory;
  const auto path = (base / raw).lexically_normal();
  if (!within(root(), path))
    return {};
  std::error_code ec;
  if (auto exact = fs::canonical(path, ec); !ec)
    return within(root(), exact) ? exact : Path{};
  Path here = root();
  for (const auto &item : path.lexically_relative(root())) {
    if (item == "." || item.empty())
      continue;
    if (item == "..")
      return {};
    auto next = fs::canonical(here / item, ec);
    if (ec) {
      const auto match = data->match(here, item);
      if (match.empty())
        return {};
      next = fs::canonical(here / match, ec);
    }
    if (ec || !within(root(), next))
      return {};
    here = next;
  }
  return here;
}
fs::path Content::require(const Path &name) const {
  return require(root(), name);
}
fs::path Content::require(const Path &base, const Path &name) const {
  auto out = find(base, name);
  if (out.empty())
    throw std::runtime_error("cannot resolve '" + name.string() + "' under " +
                             base.string());
  return out;
}
} // namespace openbus
