#include "content.hpp"
#include "omsi.hpp"
#include "platform/platform.hpp"

#include <algorithm>
#include <mutex>
#include <stdexcept>
#include <unordered_map>

namespace openbus {
namespace fs = std::filesystem;
namespace {
bool within(const fs::path &root, const fs::path &candidate) {
  return platform::within(root, candidate);
}

// Use a deterministic subset of Windows case matching covering the Western
// European game data. Exact spellings always win, even in ambiguous folders.
std::string folded(const fs::path &name) {
  auto s = platform::utf8(name);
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
  struct Directory {
    std::unordered_map<std::string, fs::path> folded, exact;
  };
  std::unordered_map<fs::path, Directory> index;

  fs::path match(const fs::path &dir, const fs::path &name) {
    std::lock_guard guard(mutex);
#ifdef _WIN32
    // An exact lookup can succeed after a caller creates a new fixture or
    // imports content. Refresh only when the filesystem actually has it.
    if (auto cached = index.find(dir);
        cached != index.end() &&
        !cached->second.folded.contains(folded(name))) {
      std::error_code error;
      if (fs::exists(dir / name, error) && !error)
        index.erase(cached);
    }
#endif
    auto [it, fresh] = index.try_emplace(dir);
    if (fresh) {
      std::error_code ec;
      for (fs::directory_iterator p(dir, ec);
           !ec && p != fs::directory_iterator{}; p.increment(ec)) {
        const auto item = p->path().filename();
        it->second.exact.emplace(platform::utf8(item), item);
        auto [found, unique] = it->second.folded.emplace(folded(item), item);
        if (!unique)
          found->second.clear();
      }
      if (ec) {
        index.erase(it);
        return {};
      }
    }
    if (const auto exact = it->second.exact.find(platform::utf8(name));
        exact != it->second.exact.end())
      return exact->second;
    const auto found = it->second.folded.find(folded(name));
    return found == it->second.folded.end() ? fs::path{} : found->second;
  }
};

Content::Content(const Path &game) : data(std::make_shared<Data>()) {
  data->root = platform::canonical(game);
  if (!fs::is_directory(data->root))
    throw std::runtime_error("content directory required: " + game.string());
}
const fs::path &Content::root() const { return data->root; }
fs::path Content::find(const Path &name) const { return find(root(), name); }

fs::path Content::find(const Path &directory, const Path &name) const {
  auto raw = platform::utf8(name);
  if (raw.empty() || raw.find('\0') != std::string::npos)
    return {};
  std::replace(raw.begin(), raw.end(), '\\', '/');
  const auto requested = platform::path(raw);
  // Absolute paths returned by the host are allowed within this content root.
  // Reject alternate streams, drive-relative paths and colons in asset names.
  if ((requested.has_root_name() && !requested.is_absolute()) ||
      platform::utf8(requested.relative_path()).find(':') != std::string::npos)
    return {};
  const auto base = directory.is_absolute() ? directory : root() / directory;
  const auto path = (base / requested).lexically_normal();
  if (!within(root(), path))
    return {};
  std::error_code ec;
  // Most installed references already resolve through the native filesystem.
  // Resolve the complete path once before the case-folded directory walk.
  if (auto exact = platform::canonical(path, ec); !ec)
    return within(root(), exact) ? exact : Path{};
  Path here = root();
  auto component = path.begin();
  for (const auto &ignored : root()) {
    (void)ignored;
    ++component;
  }
  for (; component != path.end(); ++component) {
    const auto &item = *component;
    if (item == "." || item.empty())
      continue;
    if (item == "..")
      return {};
#ifdef _WIN32
    // Directory enumeration preserves the stored spelling on case-insensitive
    // filesystems, keeping asset cache identities stable.
    const auto match = data->match(here, item);
    if (match.empty())
      return {};
    auto next = platform::canonical(here / match, ec);
#else
    auto next = platform::canonical(here / item, ec);
    if (ec) {
      const auto match = data->match(here, item);
      if (match.empty())
        return {};
      next = platform::canonical(here / match, ec);
    }
#endif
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
    throw std::runtime_error("cannot resolve '" + platform::utf8(name) +
                             "' under " + platform::utf8(base));
  return out;
}
} // namespace openbus
