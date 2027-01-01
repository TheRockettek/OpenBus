#include "map_audit.hpp"

#include "assets/assets.hpp"
#include "data_reader.hpp"
#include "terrain.hpp"
#include "world/detail.hpp"

#include <algorithm>
#include <set>
#include <sstream>

namespace openbus::app {
namespace {
namespace fs = std::filesystem;

std::string trim(std::string_view value) {
  const auto start = value.find_first_not_of(" \t\r");
  if (start == value.npos)
    return {};
  return std::string(
      value.substr(start, value.find_last_not_of(" \t\r") - start + 1));
}

class Scanner {
  Content content;
  MapAudit result;
  const AuditProgress &progress;
  AuditPhase phase = AuditPhase::Map;
  std::size_t checked = 0;

  void publish(AuditPhase next) {
    phase = next;
    if (progress)
      progress(phase, checked);
  }
  std::array<std::set<std::string>, audit_labels.size()> seen;

  std::string label(const fs::path &path) const {
    const auto relative = path.lexically_relative(content.root());
    return platform::utf8(relative.empty() ? path : relative);
  }
  template <class F> void inspect(const fs::path &file, F read) {
    try {
      read();
    } catch (const std::exception &e) {
      result.warnings.push_back(label(file) + " | " + e.what());
    }
  }

  void reference(AuditKind kind, const fs::path &base, std::string name,
                 const fs::path &source) {
    name = trim(name);
    std::replace(name.begin(), name.end(), '\\', '/');
    const auto requested = (base / platform::path(name)).lexically_normal();
    const auto file = content.find(base, platform::path(name));
    const bool available =
        !name.empty() && !file.empty() && fs::is_regular_file(file);
    const auto index = static_cast<std::size_t>(kind);
    const auto identity = key(label(available ? file : requested));
    if (!seen[index].insert(identity).second)
      return;
    ++result.counts[index].total;
    ++checked;
    if (progress)
      progress(phase, checked);
    if (!available) {
      ++result.counts[index].missing;
      result.missing.push_back(std::string(audit_labels[index]) + " | " +
                               label(requested) + " (from " + label(source) +
                               ")");
      return;
    }
    const auto ext = key(platform::utf8(file.extension()));
    if (ext == ".osc") {
      inspect(file, [&] {
        Program program;
        program.add_script(read_text(file), label(file));
        if (program.blocks.empty())
          result.warnings.push_back(label(file) +
                                    " | no recognized script blocks");
        for (const auto &note : program.notes)
          result.warnings.push_back(note);
      });
    } else if (ext == ".sco" || ext == ".bus" || ext == ".ovh" ||
               ext == ".hum" || ext == ".cfg") {
      if (kind != AuditKind::Tile)
        definition(file, ext);
      if (ext != ".cfg")
        inspect(file, [&] {
          // Release decoded meshes for each model before inspecting the next.
          assets::Library library(content);
          for (const auto &dep : library.model(file)->dependencies()) {
            using assets::Dependency;
            if (dep.state == Dependency::State::Unreadable) {
              result.warnings.push_back(label(dep.path) +
                                        " | unreadable mesh (from " +
                                        label(file) + ")");
            } else if (dep.kind == Dependency::Kind::Texture) {
              auto name = platform::utf8(dep.path);
              std::replace(name.begin(), name.end(), '\\', '/');
              const auto path = platform::path(name);
              reference(AuditKind::Dependency,
                        dep.state == Dependency::State::Available
                            ? content.root()
                            : file.parent_path() / "Texture",
                        dep.state == Dependency::State::Available
                            ? name
                            : platform::utf8(path.filename()),
                        file);
            }
          }
        });
    } else if (ext == ".sli") {
      inspect(file, [&] {
        const auto spline = world::detail::read_spline(content, file);
        for (const auto &tex : spline.textures) {
          const auto &material = tex.material;
          reference(AuditKind::Dependency,
                    material.texture.empty() ? file.parent_path() / "texture"
                                             : content.root(),
                    material.texture.empty() ? material.name
                                             : platform::utf8(material.texture),
                    file);
        }
      });
    } else if (ext == ".zug") {
      list(file, true, content.root());
    }
  }

  void definition(const fs::path &file, const std::string &ext) {
    inspect(file, [&] {
      data::Reader reader(file);
      std::string tag;
      while (reader.tag(tag)) {
        if (tag == "[script]" || tag == "[constfile]" ||
            tag == "[varnamelist]" || tag == "[stringvarnamelist]") {
          const auto count = reader.integer();
          if (count > 2048)
            reader.fail("invalid dependency count");
          for (std::uint32_t n = 0; n < count; ++n) {
            const auto name = reader.text();
            reference(AuditKind::Dependency, file.parent_path(), name, file);
            if (tag == "[script]" &&
                key(platform::utf8(platform::path(name).extension())) != ".osc")
              result.warnings.push_back(
                  label(file) +
                  " | script list contains a non-OSC file: " + name);
            if (tag == "[constfile]") {
              const auto constant =
                  content.find(file.parent_path(), platform::path(name));
              if (!constant.empty() && fs::is_regular_file(constant))
                inspect(constant, [&] {
                  Program program;
                  program.add_constants(read_text(constant), label(constant));
                });
            }
          }
        } else if ((tag == "[model]" || tag == "[sound]" ||
                    tag == "[sound_ai]") &&
                   ext != ".cfg") {
          reference(AuditKind::Dependency, file.parent_path(), reader.text(),
                    file);
        } else if ((tag == "[sound]" || tag == "[loopsound]") &&
                   ext == ".cfg") {
          const auto name = reader.text();
          if (!trim(name).empty())
            reference(AuditKind::Dependency, file.parent_path(), name, file);
        } else if (tag == "[mesh]") {
          auto folder =
              ext == ".sco" ? file.parent_path() / "Model" : file.parent_path();
          if (ext == ".cfg") {
            for (auto dir = folder;
                 dir != content.root() && dir != dir.parent_path();
                 dir = dir.parent_path()) {
              if (key(platform::utf8(dir.filename())) == "model") {
                folder = dir;
                break;
              }
            }
          }
          reference(AuditKind::Dependency, folder, reader.text(), file);
        } else if (tag == "[collision_mesh]" && ext == ".sco") {
          reference(AuditKind::Dependency, file.parent_path() / "Model",
                    reader.text(), file);
        } else if (tag == "[splinehelper]" && ext == ".sco") {
          reference(AuditKind::Spline, content.root(), reader.text(), file);
        } else if (tag == "[couple_back]" && (ext == ".bus" || ext == ".ovh")) {
          reference(AuditKind::Vehicle, file.parent_path(), reader.text(),
                    file);
        }
      }
    });
  }

  void tile(const fs::path &file) {
    inspect(file, [&] {
      data::Reader reader(file);
      std::string tag;
      while (reader.tag(tag)) {
        if (tag == "[spline]" || tag == "[spline_h]") {
          reader.integer<int>();
          reference(AuditKind::Spline, content.root(), reader.text(), file);
        } else if (tag == "[object]" || tag == "[attachobj]" ||
                   tag == "[splineattachement]" ||
                   tag == "[splineattachement_repeater]") {
          reader.integer<int>();
          if (tag == "[splineattachement_repeater]") {
            reader.integer<int>();
            reader.integer<int>();
          }
          reference(AuditKind::Object, content.root(), reader.text(), file);
        } else if (tag == "[typ]") {
          const auto name = reader.text();
          const auto ext =
              key(platform::utf8(platform::path(name).extension()));
          if (ext == ".sco" || ext == ".sli")
            reference(ext == ".sco" ? AuditKind::Object : AuditKind::Spline,
                      content.root(), name, file);
          else
            reader.fail("invalid Chrono type replacement");
        }
      }
    });
  }

  // Both indexed legacy AI lists and modern depot/weighted lists contain
  // concrete paths. Read these even when a group has no roster entries.
  void list(const fs::path &file, bool vehicles, const fs::path &base) {
    if (file.empty())
      return;
    inspect(file, [&] {
      std::istringstream input(read_text(file));
      for (std::string line; std::getline(input, line);) {
        auto name = trim(line.substr(0, line.find('\t')));
        if (name.empty() || name.starts_with("'") || name.starts_with("["))
          continue;
        const auto ext = key(platform::utf8(platform::path(name).extension()));
        if (vehicles && (ext == ".bus" || ext == ".ovh" || ext == ".zug"))
          reference(AuditKind::Vehicle, base, name, file);
        else if (!vehicles && ext == ".hum")
          reference(AuditKind::Human, base, name, file);
        else if (!vehicles && ext == ".sco")
          reference(AuditKind::Object, base, name, file);
      }
    });
  }

public:
  Scanner(const Content &root, const AuditProgress &callback)
      : content(root.root()), progress(callback) {}
  MapAudit run(const fs::path &folder) {
    publish(AuditPhase::Map);
    const auto global = content.find(folder, "global.cfg");
    if (global.empty())
      result.warnings.push_back("Missing map global.cfg");
    inspect(folder, [&] {
      const auto map = TerrainMap::load(content.require(folder, "global.cfg"));
      if (!map.duplicates.empty())
        result.warnings.push_back("Duplicate tile coordinates: " +
                                  std::to_string(map.duplicates.size()));
    });
    if (!global.empty())
      inspect(global, [&] {
        data::Reader reader(global);
        std::string tag;
        while (reader.tag(tag)) {
          if (tag == "[description]") {
            while (key(reader.text()) != "[end]") {
            }
          } else if (tag == "[map]") {
            reader.integer<int>();
            reader.integer<int>();
            const auto name = reader.text();
            reference(AuditKind::Tile, folder, name, global);
            reference(AuditKind::Tile, folder, name + ".terrain", global);
            const auto file = content.find(folder, platform::path(name));
            if (!file.empty() && fs::is_regular_file(file)) {
              tile(file);
              inspect(file, [&] {
                world::Tile parsed;
                (void)world::detail::read_layout(file, parsed);
              });
            }
          } else if (tag == "[groundtex]") {
            reference(AuditKind::Dependency, content.root(), reader.text(),
                      global);
            reference(AuditKind::Dependency, content.root(), reader.text(),
                      global);
          }
        }
      });
    publish(AuditPhase::Rosters);
    inspect(folder, [&] {
      for (const auto &entry : fs::directory_iterator(folder)) {
        const auto name = key(platform::utf8(entry.path().filename()));
        if (name.starts_with("parklist_p") && name.ends_with(".txt"))
          list(content.find(entry.path()), false, content.root());
      }
    });
    list(content.find(folder, "ailists.cfg"), true, content.root());
    list(content.find(folder, "humans.txt"), false, content.root());
    list(content.find(folder, "drivers.txt"), false, content.root());
    publish(AuditPhase::Chrono);
    const auto chrono = content.find(folder, "Chrono");
    if (!chrono.empty() && fs::is_directory(chrono)) {
      inspect(chrono, [&] {
        for (const auto &entry : fs::directory_iterator(chrono)) {
          if (entry.is_symlink() || !entry.is_directory())
            continue;
          const auto layer = entry.path();
          for (const auto &item : fs::directory_iterator(layer)) {
            const auto file = content.find(item.path());
            if (file.empty() || item.is_symlink() || !fs::is_regular_file(file))
              continue;
            if (key(platform::utf8(file.extension())) == ".map")
              tile(file);
          }
          list(content.find(layer, "ailists_#upd.cfg"), true, content.root());
          list(content.find(layer, "humans.txt"), false, content.root());
          list(content.find(layer, "drivers.txt"), false, content.root());
        }
      });
    }
    publish(AuditPhase::Report);
    std::ranges::sort(result.missing);
    std::ranges::sort(result.warnings);
    result.warnings.erase(
        std::unique(result.warnings.begin(), result.warnings.end()),
        result.warnings.end());
    publish(AuditPhase::Complete);
    return std::move(result);
  }
};
} // namespace

MapAudit audit_map(const Content &content, const fs::path &folder,
                   const AuditProgress &progress) {
  return Scanner(content, progress).run(folder);
}
} // namespace openbus::app
