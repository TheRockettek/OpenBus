#include "save_slots.hpp"
#include "journey.hpp"
#include "user_files.hpp"

#include <algorithm>
#include <iomanip>
#include <iostream>

namespace openbus::app {
namespace {
fs::path named_folder(const Content &content, bool create) {
  const auto folder = user_folder(content, false, create) / "journeys";
  if (fs::is_symlink(folder))
    throw std::runtime_error("the journeys folder cannot be a symbolic link");
  if (create)
    fs::create_directory(folder);
  return folder;
}

void add(std::vector<SavePreview> &out, const fs::path &path,
         std::string name) {
  if (fs::is_symlink(path) || !fs::is_regular_file(path) ||
      fs::hard_link_count(path) != 1)
    return;
  SavePreview row;
  try {
    row = preview_journey(path);
  } catch (const std::exception &) {
    row.bytes = fs::file_size(path);
    row.modified = fs::last_write_time(path);
  }
  row.name = std::move(name);
  out.push_back(std::move(row));
}
} // namespace

void validate_slot(std::string_view name, bool partial) {
  if (name.empty() || name.size() > 64 || name.front() == '.' ||
      name.front() == ' ' || name.find_first_of("/\\") != name.npos ||
      (!partial && (name.back() == ' ' || key(name).ends_with(".omsi"))))
    throw std::invalid_argument(
        "use a name of 1 to 64 bytes, without path, outer spaces or .omsi");
  const auto text = from_utf8(name);
  for (const auto c : text)
    if (c < 32 || (c >= 127 && c < 160) || (c >= 0x2028 && c <= 0x202e) ||
        (c >= 0x2066 && c <= 0x2069))
      throw std::invalid_argument("control character in save name");
}

fs::path slot_path(const Content &content, std::string_view name, bool create) {
  validate_slot(name);
  const auto path = name == "quick" ? quick_file(content, create)
                                    : named_folder(content, create) /
                                          (std::string(name) + ".omsi");
  if (fs::is_symlink(path) ||
      (fs::exists(path) &&
       (!fs::is_regular_file(path) || fs::hard_link_count(path) != 1)))
    throw std::runtime_error("choose a regular, unlinked journey slot");
  if (create)
    verify_output(content, path);
  return path;
}

std::vector<SavePreview> saved_journeys(const Content &content) {
  std::vector<SavePreview> rows;
  add(rows, quick_file(content, false), "quick");
  const auto folder = named_folder(content, false);
  if (fs::exists(folder))
    for (const auto &entry : fs::directory_iterator(folder)) {
      const auto &path = entry.path();
      if (path.extension() != ".omsi")
        continue;
      auto name = path.stem().string();
      if (name == "quick")
        continue;
      try {
        validate_slot(name);
      } catch (const std::invalid_argument &) {
        continue;
      }
      add(rows, path, std::move(name));
    }
  std::sort(rows.begin(), rows.end(), [](const auto &a, const auto &b) {
    return a.modified == b.modified ? a.name < b.name : a.modified > b.modified;
  });
  return rows;
}

bool resolve_slots(Options &options) {
  if (!options.list_saves && options.save_slot.empty() &&
      options.load_slot.empty())
    return false;
  const Content content(options.root.empty() ? discover_game() : options.root);
  if (options.list_saves) {
    std::cout << "name\tstatus\tversion\tticks\tdate\tclock\tmap\tbus\tnumber\t"
                 "tour\ttrip\tline\tdestination\t"
                 "stops\tonboard\tmetres\tautomatic\tbytes\n";
    for (const auto &s : saved_journeys(content)) {
      std::cout << s.name << '\t' << (s.valid ? "preview" : "unreadable")
                << '\t';
      if (s.valid) {
        std::cout << s.version << '\t' << s.ticks << '\t' << s.date << '\t'
                  << clock_string(static_cast<float>(s.seconds)) << '\t'
                  << s.map << '\t' << s.bus << '\t' << s.number << '\t'
                  << s.tour << '\t' << s.trip << '\t' << s.line << '\t'
                  << s.destination << '\t' << s.served << '\t' << s.onboard
                  << '\t' << std::fixed << std::setprecision(3) << s.distance
                  << '\t' << s.automatic << '\t';
      } else
        std::cout << std::string(15, '\t');
      std::cout << s.bytes << '\n';
    }
    return true;
  }
  if (!options.load_slot.empty())
    options.resume = slot_path(content, options.load_slot, false);
  if (!options.save_slot.empty())
    options.save = slot_path(content, options.save_slot, true);
  options.load_slot.clear();
  options.save_slot.clear();
  return false;
}
} // namespace openbus::app
