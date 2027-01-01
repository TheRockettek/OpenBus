#include "speech.hpp"
#include "data_reader.hpp"

#include <algorithm>
#include <charconv>
#include <sstream>

namespace openbus::audio::detail {
namespace {
namespace fs = std::filesystem;

std::string trim(std::string s) {
  s.resize(s.find_last_not_of(" \r\t") + 1);
  s.erase(0, s.find_first_not_of(" \t"));
  return s;
}

// The ordinary ticket pack filenames have a cue and a variant suffix.
// The parser never treats the event text as a path.
std::string cue_id(std::string name) {
  const auto separator = name.rfind('_');
  if (separator != std::string::npos) {
    const auto variant = name.substr(separator + 1);
    // Ticket_4.wav identifies the fare itself. Ticket_4_1.wav is
    // variant 1 of that fare. Do not strip a lone ticket number.
    if (!(name.starts_with("ticket_") && separator == 6) &&
        variant.size() == 1 &&
        std::string_view("123456789abc").find(variant[0]) !=
            std::string_view::npos)
      name.resize(separator);
  }
  if (name.starts_with("ticket_")) {
    const auto number = name.substr(7);
    if (number.size() >= 1 && number.size() <= 3 &&
        number.find_first_not_of("0123456789") == std::string::npos)
      return name;
    return {};
  }
  for (const auto *word :
       {"hello", "goodmorning", "goodevening", "thanks", "goodbye", "farewell",
        "pardonticket", "pardon", "badticket", "badchange", "toofew", "toomuch",
        "toobad", "toocold", "toohot", "toodark", "toolate", "toowet"})
    if (name == word)
      return name;
  return {};
}

std::vector<fs::path> entries(const fs::path &folder, std::size_t limit) {
  std::error_code ec;
  std::vector<fs::path> paths;
  for (fs::directory_iterator it(folder, ec), end;
       !ec && it != end && paths.size() < limit; it.increment(ec))
    paths.push_back(it->path());
  std::sort(paths.begin(), paths.end());
  return paths;
}
} // namespace

Speech::Speech(const Content &game, const SpeechConfig &c) : config(c) {
  const auto ticket = game.find(c.tickets);
  if (ticket.empty() || !fs::is_regular_file(ticket))
    return;
  const Content pack(ticket.parent_path());
  std::unordered_map<std::string, std::size_t> index;
  for (const auto &folder : entries(pack.root(), 256)) {
    if (!fs::is_directory(folder) || fs::is_symlink(folder))
      continue;
    Lines lines;
    for (const auto &file : entries(folder, 1024)) {
      if (key(file.extension().string()) != ".wav" ||
          !fs::is_regular_file(file) || fs::is_symlink(file))
        continue;
      const auto name = cue_id(key(file.stem().string()));
      if (!name.empty())
        lines[name].push_back(file);
    }
    if (lines.empty())
      continue;
    index[key(folder.filename().string())] = profiles.size();
    profiles.push_back(std::move(lines));
  }
  const auto map = game.find(c.map);
  auto list = [&](const char *name, std::vector<std::size_t> &voices) {
    if (map.empty())
      return;
    const auto file = game.find(map, name);
    if (file.empty())
      return;
    std::istringstream input(read_text(file));
    std::string row;
    while (voices.size() < 64 && std::getline(input, row)) {
      row = trim(row);
      if (!key(row).ends_with(".hum"))
        continue;
      const auto human = game.find(row);
      if (human.empty())
        continue;
      data::Reader reader(human);
      std::string tag;
      while (reader.tag(tag))
        if (tag == "[voice]") {
          const auto it = index.find(key(trim(reader.text())));
          if (it != index.end())
            voices.push_back(it->second);
          break;
        }
    }
  };
  list("humans.txt", passengers);
  list("drivers.txt", drivers);
  if (passengers.empty()) {
    for (std::size_t i = 0; i < profiles.size(); ++i)
      passengers.push_back(i);
  }
}

std::optional<Utterance> Speech::find(std::string_view event) {
  const auto separator = event.find(' ');
  if (separator == event.npos || event.size() > 64 || profiles.empty())
    return std::nullopt;
  std::uint64_t actor{};
  const auto [p, ec] =
      std::from_chars(event.data(), event.data() + separator, actor);
  if (ec != std::errc{} || p != event.data() + separator)
    return std::nullopt;
  auto cue = key(event.substr(separator + 1));
  const auto &pool = actor ? passengers : drivers;
  if (pool.empty())
    return std::nullopt;
  const auto seed = actor * 2654435761u + config.seed;
  auto &remembered = selections[actor % selections.size()];
  const bool same = actor && actor == remembered.actor;
  auto index = same ? remembered.voice : pool[seed % pool.size()];
  const auto greeting =
      cue == "goodmorning" || cue == "goodevening" || cue == "hello";
  const auto exit = cue == "goodbye" || cue == "farewell";
  if (!profiles[index].contains(cue) && greeting)
    cue = "hello";
  if (!profiles[index].contains(cue) && exit)
    cue = "farewell";
  if (!profiles[index].contains(cue) && actor && cue.starts_with("ticket_")) {
    // Reduced-rate requests often exist only in the youth voices.
    for (std::size_t i = 0; i < profiles.size(); ++i) {
      const auto candidate = (seed + i) % profiles.size();
      if (profiles[candidate].contains(cue)) {
        index = candidate;
        break;
      }
    }
  }
  const auto it = profiles[index].find(cue);
  if (it == profiles[index].end())
    return std::nullopt;
  if (actor)
    remembered = {actor, index};
  const auto &variants = it->second;
  auto choice = seed % variants.size();
  if (variants[choice] == last && variants.size() > 1)
    choice = (choice + 1) % variants.size();
  last = variants[choice];
  const auto where = !actor     ? config.driver
                     : greeting ? config.entrance
                     : exit     ? config.exit
                                : config.counter;
  return Utterance{last, where, actor};
}

} // namespace openbus::audio::detail
