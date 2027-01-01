#include "ai.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <set>
#include <sstream>
#include <stdexcept>

namespace openbus::timetable {
namespace {
void check(bool good, const std::string &message) {
  if (!good)
    throw std::invalid_argument(message);
}

std::string trim(std::string value) {
  const auto begin = value.find_first_not_of(" \r\t");
  return begin == value.npos
             ? std::string{}
             : value.substr(begin, value.find_last_not_of(" \r\t") - begin + 1);
}

void field(const std::string &value, bool optional = false) {
  check((value.empty() ? optional
                       : value.front() != '[' && value.front() != '\'') &&
            value.size() <= 1024 && value == trim(value) &&
            std::none_of(value.begin(), value.end(),
                         [](unsigned char c) { return c < 32 || c == 127; }),
        "empty or invalid AI group field " + value);
  (void)from_utf8(value);
}

bool car_name(std::string_view group) {
  const auto name = key(group);
  return name == "normalcars" || name == "normal cars" || name == "pkw";
}

bool date_ok(int value) {
  using namespace std::chrono;
  return value == 0 ||
         (value >= 10000101 && value <= 99991231 &&
          year_month_day{year{value / 10000},
                         month{static_cast<unsigned>(value / 100 % 100)},
                         day{static_cast<unsigned>(value % 100)}}
              .ok());
}

std::string path(std::string item) {
  std::replace(item.begin(), item.end(), '\\', '/');
  return item;
}

unsigned number(std::string_view token) {
  unsigned result = 0;
  auto [end, ec] =
      std::from_chars(token.data(), token.data() + token.size(), result);
  check(ec == std::errc{} && end == token.data() + token.size(),
        "unknown AI numeric value " + std::string(token));
  return result;
}

std::array<std::string, 5> columns(std::string line, std::size_t count) {
  std::array<std::string, 5> result;
  std::size_t first = 0;
  for (std::size_t i = 0; i < count; ++i) {
    const auto tab = line.find('\t', first);
    result[i] = trim(line.substr(first, tab - first));
    if (tab == line.npos)
      return result;
    first = tab + 1;
  }
  check(trim(line.substr(first)).empty(), "too many columns in AI group");
  return result;
}
} // namespace

int ai_stamp(std::string_view token) {
  if (token.empty() || token == "-")
    return 0;
  check(token.size() == 8, "AI vehicle dates use YYYYMMDD or -");
  const auto value = static_cast<int>(number(token));
  check(value != 0 && date_ok(value),
        "invalid AI vehicle date " + std::string(token));
  return value;
}

AiList AiList::read(const std::filesystem::path &file, bool strict) {
  AiList list;
  if (file.empty() && !strict)
    return list;
  std::istringstream in(read_text(file));
  std::size_t line = 0, total = 0;
  const auto row = [&] {
    std::string result;
    check(bool(std::getline(in, result)), "incomplete AI group");
    ++line;
    return trim(result);
  };
  AiGroup *current = nullptr;
  std::string model;
  bool body = false;
  try {
    std::string record;
    while (std::getline(in, record)) {
      ++line;
      auto raw = trim(record);
      if (raw.empty() || raw.front() == '\'')
        continue;
      if (raw.front() == '[') {
        const auto tag = key(raw);
        if (tag == "[end]") {
          check(!strict || body, "unexpected end of AI group");
          body = false;
          model.clear();
          if (current && !current->depot)
            current = nullptr;
          continue;
        }
        check(!strict || !body, "missing [end] in AI group");
        model.clear();
        if (tag == "[aigroup_2]" || tag == "[aigroup_depot]") {
          check(list.groups.size() < 4096, "too many AI groups");
          current = &list.groups.emplace_back();
          current->name = row();
          current->hof = row();
          current->depot = tag == "[aigroup_depot]";
          body = !current->depot;
        } else if (tag == "[aigroup_depot_typgroup_2]" && current &&
                   current->depot) {
          model = path(row());
          check(!model.empty(), "blank AI depot vehicle");
          body = true;
        } else {
          check(!strict, "unsupported AI group tag " + tag);
          current = nullptr;
          body = false;
        }
      } else if (body && current) {
        check(++total <= 65536, "too many AI group members");
        auto &member = current->members.emplace_back();
        try {
          if (!current->depot) {
            auto cols = columns(record, 2);
            member.file = path(cols[0]);
            member.weight = cols[1].empty() ? 1 : number(cols[1]);
          } else {
            auto cols = columns(record, 5);
            member.file = model;
            member.number = std::move(cols[0]);
            member.plate = std::move(cols[1]);
            member.paint = std::move(cols[2]);
            member.first = ai_stamp(cols[3]);
            member.last = ai_stamp(cols[4]);
          }
        } catch (const std::invalid_argument &) {
          if (strict)
            throw;
          current->members.pop_back();
        }
      } else
        check(!strict, "unexpected data outside AI group");
    }
    check(!strict || !body, "unterminated AI group");
    check(!strict || !list.groups.empty(), "empty AI list");
  } catch (const std::invalid_argument &e) {
    throw std::invalid_argument(file.string() + ":" + std::to_string(line) +
                                " " + e.what());
  }
  return list;
}

void AiList::overlay(AiList source) {
  for (auto &group : source.groups) {
    if (find(group.name))
      this->group(group.name) = std::move(group);
    else
      groups.push_back(std::move(group));
  }
}

const AiGroup *AiList::find(std::string_view name) const {
  const auto wanted = key(name);
  for (const auto &group : groups)
    if (key(group.name) == wanted)
      return &group;
  return nullptr;
}

const AiGroup *AiList::cars() const {
  for (const auto &group : groups)
    if (car_name(group.name))
      return &group;
  return nullptr;
}

AiGroup &AiList::group(std::string_view name) {
  const auto wanted = key(name);
  for (auto &group : groups)
    if (key(group.name) == wanted)
      return group;
  throw std::invalid_argument("unknown AI group " + std::string(name));
}

std::vector<std::string> AiList::validate(const Content &content) const {
  const auto calendar = [](const AiMember &m) {
    return date_ok(m.first) && date_ok(m.last) &&
           (!m.first || !m.last || m.first <= m.last);
  };
  std::set<std::string> names, reported;
  std::vector<std::string> warnings;
  std::size_t members = 0;
  bool normal = false;
  check(groups.size() <= 4096, "too many AI groups");
  for (const auto &group : groups) {
    field(group.name);
    field(group.hof, true);
    const auto label = "AI group " + group.name + " ";
    check(names.insert(key(group.name)).second, label + "appears twice");
    if (car_name(group.name)) {
      check(!normal && !group.depot,
            label + "conflicts with the civilian traffic group");
      normal = true;
    }
    check(!group.members.empty() && group.members.size() <= 4096,
          label + "needs 1..4096 members");
    std::size_t available = 0;
    for (const auto &m : group.members) {
      check(++members <= 65536, "too many AI group members");
      field(m.file);
      const std::filesystem::path file(path(m.file));
      const auto ext = key(file.extension().string());
      const auto first = key(file.begin()->string());
      check(file.is_relative() &&
                file.string().find(':') == std::string::npos &&
                std::none_of(file.begin(), file.end(),
                             [](const auto &part) {
                               return part == "." || part == "..";
                             }) &&
                ((first == "vehicles" &&
                  (ext == ".bus" || (!group.depot && ext == ".ovh"))) ||
                 (!group.depot && !car_name(group.name) && first == "trains" &&
                  ext == ".zug")),
            label + "needs an installed vehicle or train filename, got " +
                m.file);
      if (group.depot) {
        field(m.number);
        field(m.plate, true);
        field(m.paint, true);
        check(m.weight == 1 && calendar(m),
              label + "invalid depot dates or weight for " + m.number);
      } else
        check(m.number.empty() && m.plate.empty() && m.paint.empty() &&
                  !m.first && !m.last && m.weight > 0 && m.weight <= 10000,
              label + "needs a positive weight up to 10,000");
      const auto existing = content.find(file);
      if (!existing.empty()) {
        check(std::filesystem::is_regular_file(existing) &&
                  key(existing.extension().string()) == ext &&
                  key(existing.lexically_relative(content.root())
                          .begin()
                          ->string()) == first,
              label + "invalid vehicle alias " + m.file);
        ++available;
      } else if (warnings.size() < 1024 && reported.insert(key(m.file)).second)
        warnings.push_back(label + "missing vehicle " + m.file);
    }
    check(available > 0, label + "contains no available vehicles");
  }
  return warnings;
}

std::string AiList::encode() const {
  std::ostringstream out;
  for (const auto &group : groups) {
    out << (group.depot ? "[aigroup_depot]\n" : "[aigroup_2]\n") << group.name
        << '\n'
        << group.hof << '\n';
    std::string last;
    for (const auto &item : group.members) {
      auto model = path(item.file);
      std::replace(model.begin(), model.end(), '/', '\\');
      if (!group.depot)
        out << model << '\t' << item.weight << '\n';
      else {
        if (last != model) {
          if (!last.empty())
            out << "[end]\n";
          out << "\n[aigroup_depot_typgroup_2]\n" << model << '\n';
          last = model;
        }
        out << item.number << '\t' << item.plate << '\t' << item.paint << '\t';
        if (item.first)
          out << item.first;
        out << '\t';
        if (item.last)
          out << item.last;
        out << '\n';
      }
    }
    out << "[end]\n\n";
  }
  return out.str();
}

} // namespace openbus::timetable
