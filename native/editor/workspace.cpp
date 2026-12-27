#include "workspace.hpp"

#include "app/user_files.hpp"
#include "assets/standins.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <fcntl.h>
#include <limits>
#include <stdexcept>
#include <sys/file.h>
#include <system_error>
#include <unistd.h>

namespace openbus::editor {
namespace {
struct DirectoryLock {
  int fd;
  explicit DirectoryLock(const fs::path &directory)
      : fd(::open(directory.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY)) {
    if (fd < 0)
      throw std::system_error(errno, std::generic_category(),
                              "opening project directory");
    if (::flock(fd, LOCK_EX | LOCK_NB) < 0) {
      const int error = errno;
      ::close(fd);
      throw std::system_error(error, std::generic_category(),
                              "another save in the project directory");
    }
  }
  ~DirectoryLock() { ::close(fd); }
};
} // namespace

Workspace::Workspace(const Content &content, const fs::path &folder,
                     const fs::path &file)
    : content_(content), assets(content) {
  if (!file.empty()) {
    original_ = detail::read_project(content, file);
    state_ = detail::parse(content, original_);
    source_ = fs::canonical(file);
    if (!folder.empty() && content.require(folder) != state_->folder)
      throw std::runtime_error("explicit map differs from project map");
  } else
    state_ = std::make_shared<detail::Data>(content, folder);
  saved_ = project().serialize();
  base_ = TerrainMap::load(state_->folder);
  live_ = base_;
  project().apply(live_, state_->folder);
  loader_ = std::make_unique<world::Loader>(content_, state_->folder, live_);
}

TileId Workspace::tile_id(std::size_t index) const {
  const auto &t = live_.tiles.at(index);
  return {t.x, t.z};
}
world::Tile Workspace::load(std::size_t index) {
  auto tile = loader_->load(index);
  project().apply(tile, live_);
  return tile;
}

std::vector<fs::path> Workspace::catalogue(std::string_view filter,
                                           std::size_t limit) const {
  const auto needle = key(filter);
  std::vector<fs::path> files;
  for (const auto &e : fs::recursive_directory_iterator(
           content_.require("Sceneryobjects"),
           fs::directory_options::skip_permission_denied)) {
    if (e.is_symlink() || key(e.path().extension().string()) != ".sco" ||
        !e.is_regular_file())
      continue;
    auto path = e.path().lexically_relative(content_.root());
    if (key(path.generic_string()).find(needle) != std::string::npos)
      files.push_back(std::move(path));
  }
  std::sort(files.begin(), files.end());
  if (files.size() > limit)
    files.resize(limit);
  return files;
}

void Workspace::change(std::shared_ptr<detail::Data> next) {
  // The loader holds a reference to live_. Publish only after every source
  // check and all serialization limits succeed, preserving that reference.
  next->compile(base_);
  const Project candidate(next);
  const bool changed = candidate.serialize() != saved_;
  auto preview = base_;
  candidate.apply(preview, next->folder);
  live_ = std::move(preview);
  atlas_.reset();
  state_ = std::move(next);
  dirty_ = changed;
  ++revision_;
}
void Workspace::commit(detail::Step step) {
  if (!step.size())
    throw std::runtime_error("this edit has no effect");
  auto next = std::make_shared<detail::Data>(*state_);
  next->steps.resize(next->cursor);
  next->steps.emplace_back(std::move(step));
  ++next->cursor;
  change(std::move(next));
}
void Workspace::undo() {
  if (!state_->cursor)
    throw std::runtime_error("no edit to undo");
  auto next = std::make_shared<detail::Data>(*state_);
  --next->cursor;
  change(std::move(next));
}
void Workspace::redo() {
  if (state_->cursor == state_->steps.size())
    throw std::runtime_error("no edit to redo");
  auto next = std::make_shared<detail::Data>(*state_);
  ++next->cursor;
  change(std::move(next));
}

void Workspace::require_visible(const fs::path &absolute) {
  const auto model = assets.model(absolute);
  const auto &info = model->info();
  if (model->instances({{"sommerhalbjahr", 1}}).empty() &&
      !assets::standin(info))
    throw std::runtime_error("object has no usable visible geometry");
}

void Workspace::update(Site site, detail::Scenery item, std::string title) {
  detail::Step step;
  step.title = std::move(title);
  step.scenery.emplace(site, std::move(item));
  commit(std::move(step));
}

fs::path Workspace::model_path(const fs::path &relative) {
  const auto path = state_->asset_path(relative);
  (void)detail::definition(content_, path);
  require_visible(path);
  return path;
}
Site Workspace::add(TileId tile, const fs::path &relative, Point3 position,
                    float yaw) {
  const auto path = model_path(relative);
  const auto region = load(index(tile));
  std::set<std::uint32_t> used;
  for (const auto &[site, item] : state_->active.scenery)
    if (item.added)
      used.insert(site.id);
  for (const auto &obj : region.objects)
    used.insert(obj.id);
  for (const auto &spline : region.splines)
    used.insert(spline.id);
  Site site{tile, detail::first_added, 0};
  while (used.contains(site.id)) {
    if (site.id == std::numeric_limits<std::uint32_t>::max())
      throw std::runtime_error("no available scenery id");
    ++site.id;
  }
  detail::Scenery value;
  value.added = true;
  value.file = path.lexically_relative(content_.root());
  value.x = position.x;
  value.z = position.z;
  value.lift = position.y;
  value.yaw = std::remainder(yaw, 360.f);
  update(site, std::move(value), "Place scenery");
  return site;
}

detail::Scenery Workspace::describe(Site site) {
  auto selected = state_->active.scenery.find(site);
  if (selected != state_->active.scenery.end())
    return selected->second;
  const auto region = loader_->load(index(site.tile));
  const world::Instance *target = nullptr;
  for (const auto &obj : region.objects)
    if (obj.id == site.id && obj.repetition == site.repetition) {
      if (target)
        throw std::runtime_error("ambiguous scenery id and repetition");
      target = &obj;
    }
  if (!target)
    throw std::runtime_error("no such scenery on this tile");
  if (!detail::independent(region, *target))
    throw std::runtime_error("linked, helper or road object is read-only");
  detail::Scenery value;
  value.file = target->file.lexically_relative(content_.root());
  const auto file = state_->asset_path(value.file);
  (void)detail::definition(content_, file);
  require_visible(file);
  const auto p = target->transform.point({});
  value.source_x = value.x = p.x;
  value.source_z = value.z = p.z;
  return value;
}
void Workspace::pose(Site site, Point3 position, float yaw) {
  auto item = describe(site);
  item.x = position.x;
  item.z = position.z;
  item.lift = position.y;
  item.yaw = std::remainder(yaw, 360.f);
  update(site, std::move(item), "Transform scenery");
}
void Workspace::label(Site site, int slot, const std::string &value) {
  auto item = describe(site);
  item.labels[slot] = value;
  update(site, std::move(item), "Set sign text");
}
void Workspace::hidden(Site site, bool hidden) {
  auto item = describe(site);
  if (item.hidden == hidden)
    throw std::runtime_error("visibility already selected");
  item.hidden = hidden;
  update(site, std::move(item), hidden ? "Hide scenery" : "Show scenery");
}

void Workspace::save(const fs::path &destination) {
  if (destination.empty())
    throw std::runtime_error("supply a project destination");
  app::verify_output(content_, destination);
  const auto path = fs::weakly_canonical(fs::absolute(destination));
  DirectoryLock lock(path.parent_path());
  const bool replace = source_ && *source_ == path;
  if (replace) {
    if (!fs::exists(path) || detail::read_project(content_, path) != original_)
      throw std::runtime_error(
          "project changed on disk, reopen it before saving");
  } else if (fs::exists(path))
    throw std::runtime_error("new project destination already exists");
  const auto bytes = project().serialize();
  // Recheck source heights against the current on-disk terrain. The base
  // preview cache may have been populated before a content update.
  (void)detail::parse(content_, bytes);
  app::write_user_file(content_, path, bytes,
                       [](std::string_view s) { return s == detail::magic; });
  source_ = path;
  original_ = saved_ = bytes;
  dirty_ = false;
  if (::fsync(lock.fd) != 0)
    throw std::system_error(errno, std::generic_category(),
                            "saved project but could not sync directory");
}
} // namespace openbus::editor
