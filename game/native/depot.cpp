#include "depot.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <sstream>
#include <stdexcept>

namespace openbus {
namespace {
using View = std::string_view;

View strip(View s) {
  const auto first = s.find_first_not_of(" \t\r\n");
  if (first == View::npos)
    return {};
  return s.substr(first, s.find_last_not_of(" \t\r\n") + 1 - first);
}

View cell(View s) { return s.substr(0, s.find('\t')); }

int integer(View s) {
  s = strip(cell(s));
  int value = 0;
  const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), value);
  if (ec != std::errc{} || p != s.data() + s.size())
    throw std::runtime_error("expected a depot number, got '" + std::string(s) +
                             "'");
  return value;
}

std::vector<View> fields(View s) {
  std::vector<View> out;
  while (true) {
    const auto tab = s.find('\t');
    out.push_back(s.substr(0, tab));
    if (tab == View::npos)
      return out;
    s.remove_prefix(tab + 1);
  }
}

std::vector<Text> split_columns(const std::vector<View> &data,
                                std::size_t start, std::size_t n) {
  std::vector<Text> row(n);
  for (std::size_t i = 0; i < n && start + i < data.size(); ++i)
    row[i] = from_utf8(data[start + i]);
  return row;
}

int index_of(float n) {
  if (!(n >= 0 && n < 0x1p31f))
    return -1;
  return static_cast<int>(std::nearbyint(n));
}

template <class T> const T *lookup(const std::vector<T> &table, int index) {
  if (index < 0 || static_cast<std::size_t>(index) >= table.size())
    return nullptr;
  return &table[static_cast<std::size_t>(index)];
}

template <class T> int find_code(const std::vector<T> &table, int code) {
  const auto it =
      std::find_if(table.begin(), table.end(),
                   [code](const auto &t) { return t.code == code; });
  return it == table.end() ? -1 : static_cast<int>(it - table.begin());
}

Text field(const std::vector<Text> &table, int index) {
  const auto p = lookup(table, index);
  return p ? *p : Text{};
}
} // namespace

// THof.LoadFromFile (007e9700) accepts both legacy blocks and tabbed lists.
// Keep empty columns and spaces used to align the destination displays.
Depot Depot::load(const std::filesystem::path &file) {
  Depot result;
  std::istringstream stream(read_text(file));
  std::size_t line = 0, target_count = 0, stop_count = 0;
  std::string text;
  auto next = [&]() {
    if (!std::getline(stream, text))
      return false;
    ++line;
    if (text.ends_with('\r'))
      text.pop_back();
    return true;
  };
  auto read = [&]() -> View {
    if (!next())
      throw std::runtime_error("unexpected end of depot file");
    return cell(text);
  };
  auto count = [&](int limit) {
    const int n = integer(read());
    if (n < 0 || n > limit)
      throw std::runtime_error("invalid depot entry count");
    return static_cast<std::size_t>(n);
  };
  auto read_many = [&](std::size_t n) {
    std::vector<Text> values;
    for (std::size_t i = 0; i < n; ++i)
      values.push_back(from_utf8(read()));
    return values;
  };
  try {
    while (next()) {
      const auto tag = key(strip(cell(text)));
      if (tag == "[name]")
        result.name = from_utf8(strip(read()));
      else if (tag == "[servicetrip]")
        result.service_trip = from_utf8(strip(read()));
      else if (tag == "[global_strings]")
        result.globals = read_many(count(4096));
      else if (tag == "stringcount_terminus")
        target_count = count(255);
      else if (tag == "stringcount_busstop")
        stop_count = count(255);
      else if (tag == "[addterminus]" || tag == "[addterminus_allexit]") {
        const auto code = integer(read());
        const auto id = from_utf8(strip(read()));
        result.termini.push_back(
            {code, id, tag.ends_with("allexit]"), read_many(target_count)});
      } else if (tag == "[addbusstop]") {
        const auto id = from_utf8(strip(read()));
        result.stops.push_back({id, read_many(stop_count)});
      } else if (tag == "[addterminus_list]" || tag == "[addbusstop_list]") {
        const bool targets = tag == "[addterminus_list]";
        while (true) {
          if (!next())
            throw std::runtime_error("unterminated depot list");
          if (key(strip(cell(text))) == "[end]")
            break;
          if (strip(text).empty())
            continue;
          const auto cells = fields(text);
          if (targets) {
            if (cells.size() < 3)
              throw std::runtime_error("incomplete terminus row");
            result.termini.push_back({integer(cells[1]),
                                      from_utf8(strip(cells[2])),
                                      key(strip(cells[0])) == "{allex}",
                                      split_columns(cells, 3, target_count)});
          } else {
            result.stops.push_back({from_utf8(strip(cells[0])),
                                    split_columns(cells, 1, stop_count)});
          }
        }
      } else if (tag == "[infosystem_trip]") {
        const auto code = integer(read());
        const auto description = from_utf8(strip(read()));
        const auto target = integer(read());
        result.routes.push_back(
            {code, description, target, from_utf8(read()), {}});
      } else if (tag == "[infosystem_busstop_list]") {
        if (result.routes.empty())
          throw std::runtime_error("bus stop list without a trip");
        result.routes.back().stops = read_many(count(65536));
      }
    }
  } catch (const std::exception &e) {
    throw std::runtime_error(file.string() + ":" + std::to_string(line) + ": " +
                             e.what());
  }
  return result;
}

// TRoadVehicleInst.ScriptCallback (007d2aec). Callback numbers are the
// zero-based positions in program/callbacklist_roadvehicle.txt, not Windows DLL
// imports.
bool Depot::handle(View call, Machine &vm) const {
  const int n = index_of(vm.stack[0]);
  int output = -1;
  if (call == "getrouteindex")
    output = find_code(routes, n);
  else if (call == "getterminusindex")
    output = find_code(termini, n);
  else if (call == "getterminuscode") {
    if (const auto t = lookup(termini, n))
      output = t->code;
  } else if (call == "getrouteterminusindex") {
    if (const auto r = lookup(routes, n))
      output = find_code(termini, r->terminus_code);
  } else if (call == "getbusstopcount") {
    if (const auto r = lookup(routes, n))
      output = static_cast<int>(r->stops.size());
  } else if (call == "getbusstopindex") {
    const auto id = vm.take_string();
    const auto found =
        std::find_if(stops.begin(), stops.end(),
                     [&](const auto &stop) { return stop.id == id; });
    vm.push(found == stops.end() ? -1.0f
                                 : static_cast<float>(found - stops.begin()));
    return true;
  } else if (call == "getdepotstringglobal") {
    vm.take_number();
    vm.push(field(globals, n));
    return true;
  } else if (call == "getbusstopstring" || call == "getterminusstring" ||
             call == "getroutebusstopident") {
    vm.take_number();
    const int row = index_of(vm.take_number());
    Text result;
    if (call == "getbusstopstring") {
      if (const auto s = lookup(stops, row))
        result = field(s->fields, n);
    } else if (call == "getterminusstring") {
      if (const auto t = lookup(termini, row))
        result = field(t->fields, n);
    } else if (const auto r = lookup(routes, row))
      result = field(r->stops, n);
    vm.push(std::move(result));
    return true;
  } else
    return false;
  vm.stack[0] = static_cast<float>(output);
  return true;
}

// The display host assigns process-local handles in sorted file order.
// A game session may enumerate the same .oft files in a different order.
void VehicleHost::load_fonts(const std::filesystem::path &folder) {
  std::vector<std::filesystem::path> index;
  for (const auto &item : std::filesystem::directory_iterator(folder))
    if (item.is_regular_file() &&
        key(item.path().extension().string()) == ".oft")
      index.push_back(item.path());
  std::sort(index.begin(), index.end());
  fonts.clear();
  int ordinal = 0;
  for (const auto &file : index) {
    std::istringstream input(read_text(file));
    std::string line;
    while (std::getline(input, line)) {
      if (key(strip(line)) == "[newfont]" && std::getline(input, line)) {
        fonts.try_emplace(from_utf8(strip(line)), ordinal++);
        break;
      }
    }
  }
}

bool VehicleHost::handle(View name, Machine &vm) const {
  if (name == "nrspecrandom")
    vm.stack[0] = vm.vehicle_random(number, vm.stack[0]);
  else if (name == "getttdelay")
    vm.push(delay_seconds);
  else if (name == "getttbusstopcount")
    vm.push(schedule ? static_cast<float>(schedule->stops.size()) : 0);
  else if (name == "getttbusstopindex")
    vm.push(schedule ? static_cast<float>(next_stop) : -1);
  else if (name == "getttlinestring")
    vm.push(schedule ? schedule->line : Text{});
  else if (name == "getttterminusindex") {
    float output = -1;
    if (depot && schedule) {
      const auto &items = depot->termini;
      const auto it =
          std::find_if(items.begin(), items.end(), [&](const auto &t) {
            return t.name == schedule->target;
          });
      if (it != items.end())
        output = static_cast<float>(it - items.begin());
    }
    vm.push(output);
  } else if (name == "getttbusstopname" || name == "getttbusstopdep" ||
             name == "getttbusstoparr") {
    const auto stop =
        schedule ? lookup(schedule->stops, index_of(vm.stack[0])) : nullptr;
    if (name == "getttbusstopname") {
      vm.take_number();
      vm.push(stop ? stop->name : Text{});
    } else {
      vm.stack[0] =
          stop ? (name == "getttbusstopdep" ? stop->departure : stop->arrival)
               : 0;
    }
  } else if (name == "getticketname") {
    const auto id = index_of(vm.take_number());
    const auto ticket = tickets ? lookup(*tickets, id) : nullptr;
    vm.push(ticket ? ticket->display_name : Text{});
  } else if (name == "getticketvalue") {
    const auto ticket =
        tickets ? lookup(*tickets, index_of(vm.stack[0])) : nullptr;
    vm.stack[0] = ticket ? ticket->value : 0;
  } else if (name == "givechangecoin") {
    vm.notify("change", std::to_string(index_of(vm.take_number())));
  } else if (name == "getheightabovepoint") {
    const auto x = vm.stack[2], y = vm.stack[0], z = vm.stack[1];
    if (!(y > 1) && !height_above_point)
      return false;
    vm.take_number();
    vm.take_number();
    vm.stack[0] = y > 1 ? 1024.0f : height_above_point(x, y, z);
  } else if (name == "getfontindex") {
    const auto font = fonts.find(vm.take_string());
    vm.push(font == fonts.end() ? -1.0f : static_cast<float>(font->second));
  } else if (name == "gethumancountonpathlink" ||
             name == "gethumancountonseat") {
    const auto &counts =
        name == "gethumancountonseat" ? seat_occupants : path_occupants;
    const auto found = counts.find(index_of(vm.stack[0]));
    vm.stack[0] =
        found == counts.end() ? 0.0f : static_cast<float>(found->second);
  } else {
    // The bus can run in free drive on a map without a matching HOF.
    // Perform the same stack operations as an empty depot. Unknown
    // callback names must still reach Machine::unhandled.
    static const Depot empty;
    return (depot ? *depot : empty).handle(name, vm);
  }
  return true;
}
} // namespace openbus
