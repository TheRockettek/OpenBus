#include "commands.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace openbus::timetable {
namespace {
using Index = std::size_t;

void check(bool ok, std::string message) {
  if (!ok)
    throw std::invalid_argument(std::move(message));
}

unsigned number(std::string_view token) {
  unsigned value = 0;
  auto [end, ec] =
      std::from_chars(token.data(), token.data() + token.size(), value);
  check(ec == std::errc{} && end == token.data() + token.size(),
        "expected a nonnegative integer, got " + std::string(token));
  return value;
}

bool player(std::string_view token) {
  if (key(token) == "player")
    return true;
  if (key(token) == "ai")
    return false;
  throw std::invalid_argument("expected player or ai");
}

unsigned mode(std::string_view token) {
  const auto name = key(token);
  if (name == "stop")
    return 0;
  if (name == "request")
    return 1;
  if (name == "pass")
    return 2;
  const auto n = number(name);
  check(n <= 3, "stopping mode outside 0..3");
  return n;
}

std::optional<float> time_field(std::string_view text) {
  if (text == "-")
    return {};
  return parse_time(text);
}

template <class Items> auto &item(Items &items, Index index) {
  check(index < items.size(), "index " + std::to_string(index) +
                                  " exceeds item count " +
                                  std::to_string(items.size()));
  return items[index];
}

template <class Items> void erase_at(Items &items, Index index) {
  (void)item(items, index);
  items.erase(items.begin() + static_cast<std::ptrdiff_t>(index));
}

template <class Items> void erase_named(Items &items, const std::string &name) {
  const auto it =
      std::find_if(items.begin(), items.end(), [&](const auto &data) {
        return key(data.name) == key(name);
      });
  check(it != items.end(), "unknown name " + name);
  items.erase(it);
}

void stops(Trip &trip, Index index, bool removing, Id id = 0,
           bool on_track = false) {
  check(on_track != trip.track.empty(),
        "a track station needs a physical marker");
  check(index <= trip.stops.size(), "stop index outside current stop list");
  if (removing)
    erase_at(trip.stops, index);
  else {
    check(trip.stops.size() < 4096, "trip has too many stops");
    Station stop;
    stop.id = id;
    trip.stops.insert(trip.stops.begin() + static_cast<std::ptrdiff_t>(index),
                      stop);
  }
  // Manual times belong to the original occurrence, including on a loop.
  for (auto &profile : trip.profiles) {
    std::map<Index, Schedule::Timing> shifted;
    for (const auto &[i, entry] : profile.overrides) {
      if (removing && i == index)
        continue;
      shifted[i < index ? i : removing ? i - 1 : i + 1] = entry;
    }
    profile.overrides = std::move(shifted);
  }
}

void auto_profile(Project &project, Trip &trip, const std::string &name,
                  float speed, float dwell) {
  check(speed > 0 && speed <= 160 && dwell >= 0 && dwell <= 900,
        "invalid speed or dwell");
  check(trip.stops.size() >= 2,
        "automatic timing requires at least two stations");
  const auto *links =
      trip.track.empty() ? &project.base().link_lengths() : nullptr;
  Profile result{name, 0, {}};
  float time = 0;
  for (Index i = 1; i < trip.stops.size(); ++i) {
    float metres = trip.stops[i].distance - trip.stops[i - 1].distance;
    if (links) {
      const auto it = links->find({trip.stops[i - 1].id, trip.stops[i].id});
      check(it != links->end(), "unknown station link for timing assistant");
      metres = it->second;
    }
    check(metres > 0, "non-increasing station distances");
    time += metres * 3.6f / speed;
    if (i + 1 < trip.stops.size() && dwell > 0) {
      const auto arrival = std::round(time);
      time += dwell;
      result.overrides[i] = {arrival, std::round(time), 0};
    }
  }
  result.duration = std::ceil(time);
  if (!links) {
    result.overrides[0] = {0, 0, 0};
    result.overrides[trip.stops.size() - 1] = {result.duration, result.duration,
                                               0};
  }
  trip.profiles.push_back(std::move(result));
}

// Parallel profiles share an ordered run of physical platform IDs. Read
// both sides first, including when copying within one profile on a loop.
void copy_span(Project &project, const Departure &target, Index first,
               const Departure &source, Index start, Index count) {
  auto &trip = project.trip(target.trip);
  auto &profile = item(trip.profiles, target.profile);
  const auto to = project.schedule(target), from = project.schedule(source);
  check(
      count >= 2 && first < to.stops.size() &&
          count <= to.stops.size() - first && start < from.stops.size() &&
          count <= from.stops.size() - start,
      "parallel timing needs at least two matching rows within both profiles");
  const auto &anchor = to.stops[first];
  const auto &origin = from.stops[start];
  const auto prior = profile.overrides.find(first);
  const bool arrival = prior != profile.overrides.end() &&
                       prior->second.arrival && !prior->second.departure;
  const auto shift = arrival ? anchor.arrival - origin.arrival
                             : anchor.departure - origin.departure;
  float end = first ? to.stops[first - 1].departure : 0;
  for (Index i = 0; i < count; ++i) {
    const auto &row = from.stops[start + i];
    check(row.object_id && row.object_id == to.stops[first + i].object_id,
          "different platform at target row " + std::to_string(first + i));
    const auto arrive = std::max(end, row.arrival + shift);
    const auto depart = std::max(arrive, row.departure + shift);
    profile.overrides[first + i] = {arrive, depart, row.stopping};
    end = depart;
  }
  // A longer source span cannot put later anchors before its new end.
  for (auto at = profile.overrides.lower_bound(first + count);
       at != profile.overrides.end(); ++at) {
    auto &t = at->second;
    if (t.arrival)
      t.arrival = std::max(*t.arrival, end);
    if (t.departure)
      t.departure = std::max(*t.departure, end);
  }
  profile.duration = std::max(profile.duration, end);
}

using Tokens = std::vector<std::string>;
void command(Project &project, const Tokens &t) {
  if (t.empty())
    return;
  const auto op = key(t.front());
  auto expect = [&](Index n, Index max = 0) {
    check(t.size() >= n && t.size() <= (max ? max : n),
          "wrong argument count for " + op);
  };
  auto idx = [&](Index n) { return number(t.at(n)); };
  if (op == "route-track" || op == "route-trip") {
    const bool calls = op == "route-trip";
    const std::size_t start = calls ? 5 : 2;
    expect(start + 4, 4100);
    check((t.size() - start) % 2 == 0, op + " expects tile and marker pairs");
    std::vector<Project::Waypoint> waypoints;
    for (Index i = start; i < t.size(); i += 2)
      waypoints.emplace_back(idx(i), idx(i + 1));
    if (calls) {
      Trip service{t[1], t[4], t[3], t[2], {}, {}};
      project.route_track(t[2], waypoints, &service.stops);
      project.trips.push_back(std::move(service));
    } else
      project.route_track(t[1], waypoints);
  } else if (op == "track" || op == "import-track" || op == "derive-track") {
    expect(op == "derive-track" ? 3 : 2, op == "track" ? 2 : 3);
    if (op == "import-track")
      project.import_track(t[1], t.size() == 3 ? t[2] : "");
    else if (op == "derive-track")
      project.derive_track(t[1], t[2]);
    else {
      check(!project.find_track(t[1]), "duplicate track " + t[1]);
      project.tracks.push_back({t[1], {}});
    }
  } else if (op == "set-track") {
    expect(3);
    auto &track = project.track(t[1]);
    for (auto &trip : project.trips)
      if (key(trip.track) == key(track.name))
        trip.track = t[2];
    track.name = t[2];
  } else if (op == "remove-track") {
    expect(2);
    erase_named(project.tracks, t[1]);
  } else if (op == "append-path" || op == "insert-path" ||
             op == "replace-path") {
    const Index start = op == "append-path" ? 2 : 3;
    expect(start + 3);
    auto &paths = project.track(t[1]).paths;
    const auto at = start == 2 ? paths.size() : Index(idx(2));
    check(at <= paths.size() &&
              idx(start + 2) <= std::numeric_limits<int>::max(),
          "invalid track path position");
    auto lane = project.path(idx(start), idx(start + 1),
                             static_cast<int>(idx(start + 2)));
    if (op == "replace-path")
      item(paths, at) = std::move(lane);
    else {
      check(paths.size() < 100000, "too many paths");
      paths.insert(paths.begin() + static_cast<std::ptrdiff_t>(at),
                   std::move(lane));
    }
  } else if (op == "remove-path") {
    expect(3);
    erase_at(project.track(t[1]).paths, idx(2));
  } else if (op == "track-trip") {
    expect(5);
    project.trips.push_back(
        {t[1], t[3], t[2], project.track(t[4]).name, {}, {}});
  } else if (op == "assign-track") {
    expect(3);
    project.assign_track(project.trip(t[1]), project.track(t[2]));
  } else if (op == "collect-stops") {
    expect(2);
    auto &trip = project.trip(t[1]);
    check(trip.stops.empty(), "collect-stops requires an empty trip");
    auto candidates = project.suggestions(project.track(trip.track));
    check(!candidates.empty() && candidates.size() <= 4096,
          "expected 1..4096 nearby track markers");
    trip.stops = std::move(candidates);
  } else if (op == "track-stop" || op == "insert-track-stop" ||
             op == "replace-track-stop") {
    const Index start = op == "track-stop" ? 2 : 3;
    expect(start + 2, start + 3);
    auto &trip = project.trip(t[1]);
    const auto at = start == 2 ? trip.stops.size() : Index(idx(2));
    check(at <= trip.stops.size(), "track stop row outside trip");
    const auto entry = t.size() == start + 3
                           ? std::optional<Index>(idx(start + 2))
                           : std::nullopt;
    const auto prior = at == 0 ? -1.f : trip.stops[at - 1].distance;
    auto next = project.locate(project.track(trip.track), idx(start),
                               idx(start + 1), entry, prior);
    if (op != "replace-track-stop")
      stops(trip, at, false, next.id, true);
    item(trip.stops, at) = std::move(next);
  } else if (op == "remove-track-stop") {
    expect(3);
    stops(project.trip(t[1]), idx(2), true, 0, true);
  } else if (op == "import-group") {
    expect(2, 3);
    project.import_group(t[1], t.size() == 3 ? t[2] : "");
  } else if (op == "group") {
    expect(3, 4);
    const auto kind = key(t[2]);
    check(kind == "weighted" || kind == "depot", "expected weighted or depot");
    check(!project.ai.find(t[1]), "duplicate AI group " + t[1]);
    project.ai.groups.push_back(
        {t[1], t.size() == 4 ? t[3] : "", kind == "depot", {}});
  } else if (op == "set-group") {
    expect(4);
    auto &group = project.ai.group(t[1]);
    for (auto &line : project.lines)
      for (auto &tour : line.tours)
        if (key(tour.group) == key(group.name))
          tour.group = t[2];
    group.name = t[2];
    group.hof = t[3];
  } else if (op == "remove-group") {
    expect(2);
    erase_named(project.ai.groups, t[1]);
  } else if (op == "clear-group") {
    expect(2);
    project.ai.group(t[1]).members.clear();
  } else if (op == "remove-member") {
    expect(3);
    erase_at(project.ai.group(t[1]).members, idx(2));
  } else if (op == "member" || op == "depot-bus" || op == "replace-member" ||
             op == "replace-bus") {
    const bool depot = op == "depot-bus" || op == "replace-bus";
    const bool replace = op.starts_with("replace-");
    const Index start = replace ? 3 : 2;
    expect(start + 2, start + (depot ? 6 : 2));
    auto &group = project.ai.group(t[1]);
    check(group.depot == depot,
          depot ? "expected a depot group" : "expected a weighted group");
    AiMember member;
    member.file = t[start];
    if (depot) {
      member.number = t[start + 1];
      if (t.size() > start + 2)
        member.plate = t[start + 2];
      if (t.size() > start + 3)
        member.paint = t[start + 3];
      if (t.size() > start + 4)
        member.first = ai_stamp(t[start + 4]);
      if (t.size() > start + 5)
        member.last = ai_stamp(t[start + 5]);
    } else
      member.weight = idx(start + 1);
    if (replace)
      item(group.members, idx(2)) = std::move(member);
    else {
      check(group.members.size() < 4096, "too many AI group members");
      group.members.push_back(std::move(member));
    }
  } else if (op == "import-line" || op == "import-trip") {
    expect(2, 3);
    const auto alias = t.size() == 3 ? t[2] : "";
    if (op == "import-line")
      project.import_line(t[1], alias);
    else
      project.import_trip(t[1], alias);
  } else if (op == "line") {
    expect(2, 4);
    project.lines.push_back({t[1],
                             t.size() >= 3 ? player(t[2]) : true,
                             t.size() >= 4 ? idx(3) : 1,
                             {}});
  } else if (op == "set-line") {
    expect(5);
    auto &line = project.line(t[1]);
    line.name = t[2];
    line.player = player(t[3]);
    line.priority = idx(4);
  } else if (op == "remove-line") {
    expect(2);
    erase_named(project.lines, t[1]);
  } else if (op == "tour" || op == "set-tour") {
    const bool add = op == "tour";
    expect(add ? 5 : 6);
    auto &tours = project.line(t[1]).tours;
    auto &tour = add ? tours.emplace_back() : item(tours, idx(2));
    Index first = add ? 2 : 3;
    tour.name = t[first];
    tour.group = t[first + 1];
    tour.days = parse_days(t[first + 2]);
  } else if (op == "days") {
    expect(4);
    item(project.line(t[1]).tours, idx(2)).days = parse_days(t[3]);
  } else if (op == "clear-tour" || op == "remove-tour") {
    expect(3);
    auto &tours = project.line(t[1]).tours;
    if (op == "clear-tour")
      item(tours, idx(2)).trips.clear();
    else
      erase_at(tours, idx(2));
  } else if (op == "append" || op == "insert" || op == "replace") {
    const bool add = op == "append";
    expect(add ? 6 : 7);
    auto &trips = item(project.line(t[1]).tours, idx(2)).trips;
    const auto first = add ? 3u : 4u;
    const auto pos = add ? trips.size() : idx(3);
    Departure departure{t[first], idx(first + 1), parse_time(t[first + 2])};
    if (op == "replace")
      item(trips, pos) = departure;
    else {
      check(pos <= trips.size(), "departure position outside the tour");
      trips.insert(trips.begin() + static_cast<std::ptrdiff_t>(pos), departure);
    }
  } else if (op == "remove-entry") {
    expect(4);
    erase_at(item(project.line(t[1]).tours, idx(2)).trips, idx(3));
  } else if (op == "shift") {
    expect(4);
    const float delta = numeric(t[3]);
    for (auto &dep : item(project.line(t[1]).tours, idx(2)).trips)
      dep.start += delta;
  } else if (op == "repeat") {
    expect(9, 198);
    check(t.size() % 3 == 0,
          "repeat takes one or more trip/profile/offset groups");
    auto &departures = item(project.line(t[1]).tours, idx(2)).trips;
    const auto start = parse_time(t[3]), interval = parse_time(t[4]);
    const auto count = idx(5);
    check(count && interval > 0 && count <= 10000 &&
              departures.size() + count * ((t.size() - 6) / 3) <= 10000,
          "invalid repeat interval or count");
    for (unsigned i = 0; i < count; ++i)
      for (Index j = 6; j < t.size(); j += 3) {
        const auto offset = parse_time(t[j + 2]);
        check(offset < interval,
              "cycle offset must be shorter than the interval");
        departures.push_back(
            {t[j], idx(j + 1),
             start + static_cast<float>(i) * interval + offset});
      }
  } else if (op == "trip") {
    expect(5, 4100);
    Trip trip{t[1], t[3], t[2], {}, {}, {}};
    for (Index i = 4; i < t.size(); ++i)
      stops(trip, trip.stops.size(), false, idx(i));
    project.trips.push_back(std::move(trip));
  } else if (op == "set-trip") {
    expect(5);
    auto &trip = project.trip(t[1]);
    for (auto &line : project.lines)
      for (auto &tour : line.tours)
        for (auto &dep : tour.trips)
          if (key(dep.trip) == key(trip.name))
            dep.trip = t[2];
    trip.name = t[2];
    trip.line = t[3];
    trip.destination = t[4];
  } else if (op == "remove-trip") {
    expect(2);
    erase_named(project.trips, t[1]);
  } else if (op == "connect") {
    expect(3, 4098);
    auto &trip = project.trip(t[1]);
    check(!trip.stops.empty(), "connect requires an origin");
    for (Index j = 2; j < t.size(); ++j) {
      const auto path = project.connect(trip.stops.back().id, idx(j));
      for (Index i = 1; i < path.size(); ++i)
        stops(trip, trip.stops.size(), false, path[i]);
    }
  } else if (op == "append-stop") {
    expect(3);
    auto &trip = project.trip(t[1]);
    stops(trip, trip.stops.size(), false, idx(2));
  } else if (op == "insert-stop" || op == "remove-stop" ||
             op == "replace-stop") {
    expect(op == "remove-stop" ? 3 : 4);
    auto &trip = project.trip(t[1]);
    if (op == "replace-stop") {
      check(trip.track.empty(),
            "legacy station entries must retain their track");
      item(trip.stops, idx(2)).id = idx(3);
    } else
      stops(trip, idx(2), op == "remove-stop",
            op == "remove-stop" ? 0 : idx(3));
  } else if (op == "profile") {
    expect(4);
    auto &trip = project.trip(t[1]);
    auto &profile =
        trip.profiles.emplace_back(Profile{t[2], parse_time(t[3]), {}});
    if (!trip.track.empty() && trip.stops.size() >= 2) {
      profile.overrides[0] = {0, 0, 0};
      profile.overrides[trip.stops.size() - 1] = {profile.duration,
                                                  profile.duration, 0};
    }
  } else if (op == "set-profile") {
    expect(5);
    auto &profile = item(project.trip(t[1]).profiles, idx(2));
    profile.name = t[3];
    profile.duration = parse_time(t[4]);
  } else if (op == "copy-profile") {
    expect(4);
    auto &profiles = project.trip(t[1]).profiles;
    auto copy = item(profiles, idx(2));
    copy.name = t[3];
    profiles.push_back(std::move(copy));
  } else if (op == "remove-profile") {
    expect(3);
    auto &profiles = project.trip(t[1]).profiles;
    const auto index = idx(2);
    check(!profiles.empty() && index == profiles.size() - 1,
          "only the last profile may be removed, preserving ordinals");
    profiles.pop_back();
  } else if (op == "auto-profile") {
    expect(5);
    auto_profile(project, project.trip(t[1]), t[2], numeric(t[3]),
                 parse_time(t[4]));
  } else if (op == "copy-span") {
    expect(8);
    copy_span(project, {t[1], idx(2), 0}, idx(3), {t[4], idx(5), 0}, idx(6),
              idx(7));
  } else if (op == "timing" || op == "clear-timing") {
    expect(op == "timing" ? 7 : 4);
    const auto row = idx(3);
    auto &trip = project.trip(t[1]);
    (void)item(trip.stops, row);
    auto &profile = item(trip.profiles, idx(2));
    if (op == "timing")
      profile.overrides[row] = {time_field(t[4]), time_field(t[5]), mode(t[6])};
    else
      profile.overrides.erase(row);
  } else
    throw std::invalid_argument("unknown timetable command " + t[0]);
}

} // namespace

Date parse_date(std::string_view text) {
  check(text.size() == 10 && text[4] == '-' && text[7] == '-',
        "expected YYYY-MM-DD");
  const unsigned y = number(text.substr(0, 4)), m = number(text.substr(5, 2)),
                 d = number(text.substr(8, 2));
  Date result{std::chrono::year{static_cast<int>(y)}, std::chrono::month{m},
              std::chrono::day{d}};
  check(y >= 1000 && result.ok(), "invalid timetable date");
  return result;
}

float parse_time(std::string_view text) {
  const auto first = text.find(':');
  float result = 0;
  if (first == text.npos)
    result = numeric(text);
  else {
    const auto second = text.find(':', first + 1);
    const auto h = number(text.substr(0, first)),
               m = number(text.substr(first + 1, second - first - 1));
    const auto s = second == text.npos ? 0.f : numeric(text.substr(second + 1));
    check(h <= 48 && m < 60 && s >= 0 && s < 60, "expected HH:MM or HH:MM:SS");
    result = static_cast<float>(h * 3600 + m * 60) + s;
  }
  check(result >= 0 && result <= 172800, "time outside 00:00..48:00");
  return result;
}

unsigned parse_days(std::string_view text) {
  if (text.find_first_not_of("0123456789") == text.npos) {
    const auto value = number(text);
    check(value <= 1023 && (value & 255),
          "expected at least one day in the mask");
    return value;
  }
  static const std::map<std::string, unsigned> labels = {
      {"mon", 1},     {"tue", 2},     {"wed", 4},       {"thu", 8},
      {"fri", 16},    {"sat", 32},    {"sun", 64},      {"holiday", 128},
      {"term", 256},  {"break", 512}, {"weekdays", 31}, {"weekend", 96},
      {"daily", 127}, {"all", 255}};
  unsigned mask = 0;
  for (;;) {
    const auto split = text.find(',');
    const auto token = key(text.substr(0, split));
    const auto it = labels.find(token);
    check(it != labels.end(), "unknown service day " + token);
    mask |= it->second;
    if (split == text.npos)
      break;
    text.remove_prefix(split + 1);
  }
  check(mask & 255, "select a weekday or holiday");
  return mask;
}

std::string clock_label(float seconds) {
  if (!(seconds >= 0 && seconds <= 999999))
    return "?";
  auto n = static_cast<unsigned>(std::round(seconds));
  std::ostringstream out;
  out << std::setfill('0') << std::setw(2) << n / 3600 << ':' << std::setw(2)
      << n / 60 % 60 << ':' << std::setw(2) << n % 60;
  return out.str();
}

void apply(Project &project, std::string_view commands) {
  check(commands.size() <= 4 * 1024 * 1024 &&
            commands.find('\0') == commands.npos,
        "invalid timetable command file");
  auto result = project;
  std::istringstream input{std::string(commands)};
  Index lineno = 0;
  // Bound expansion as well as command text. In particular a very short
  // repeat command can otherwise materialise 10,000 departures per line.
  Index budget = 262144;
  std::string line;
  while (std::getline(input, line)) {
    ++lineno;
    try {
      Tokens tokens;
      std::istringstream fields(line);
      while (fields >> std::ws &&
             fields.peek() != std::char_traits<char>::eof() &&
             fields.peek() != '#') {
        std::string token;
        check(bool(fields >> std::quoted(token)),
              "expected a complete quoted argument");
        check(token.size() <= 1024 && tokens.size() < 4100,
              "command exceeds size limit");
        tokens.push_back(std::move(token));
      }
      if (tokens.empty())
        continue;
      std::size_t cost = tokens.size();
      const auto operation = key(tokens[0]);
      if (operation == "repeat" && tokens.size() >= 9) {
        const auto repeats = number(tokens[5]);
        check(repeats <= 10000, "too many cycles");
        cost += repeats * ((tokens.size() - 6) / 3);
      } else if (operation.starts_with("import-") ||
                 operation == "copy-profile")
        cost += 64;
      check(cost <= budget, "command file expansion limit exceeded");
      budget -= cost;
      command(result, tokens);
    } catch (const std::exception &e) {
      throw std::invalid_argument("timetable command " +
                                  std::to_string(lineno) + ", " + e.what());
    }
  }
  project = std::move(result);
}

std::string_view command_help() {
  return R"(Quote names containing spaces. Use zero-based indices. Times accept seconds or HH:MM[:SS].

  import-line SOURCE [ALIAS]               import-trip SOURCE [ALIAS]
  line NAME [player|ai [PRIORITY]]         set-line NAME NEW player|ai PRIORITY
  remove-line NAME                         remove-trip NAME
  tour LINE NAME GROUP DAYS                set-tour LINE INDEX NAME GROUP DAYS
  days LINE TOUR DAYS                      clear-tour LINE TOUR
  remove-tour LINE TOUR                    shift LINE TOUR SIGNED_SECONDS
  append LINE TOUR TRIP PROFILE TIME       remove-entry LINE TOUR INDEX
  insert LINE TOUR INDEX TRIP PROFILE TIME
  replace LINE TOUR INDEX TRIP PROFILE TIME
  repeat LINE TOUR START INTERVAL COUNT TRIP PROFILE OFFSET [TRIP PROFILE OFFSET ...]
  trip NAME LINE DESTINATION FIRST_ID [NEXT_ID ...]
  set-trip NAME NEW LINE DESTINATION       connect TRIP TO_ID [TO_ID ...]
  append-stop TRIP ID                      remove-stop TRIP INDEX
  insert-stop TRIP INDEX ID                replace-stop TRIP INDEX ID
  profile TRIP NAME DURATION               set-profile TRIP INDEX NAME DURATION
  copy-profile TRIP INDEX NAME             remove-profile TRIP LAST_INDEX
  copy-span TRIP PROFILE ROW SOURCE_TRIP SOURCE_PROFILE SOURCE_ROW COUNT
  auto-profile TRIP NAME SPEED_KMH DWELL
  timing TRIP PROFILE ROW ARRIVAL|- DEPARTURE|- stop|request|pass|3
  clear-timing TRIP PROFILE ROW
  track NAME                               import-track SOURCE [ALIAS]
  route-track NAME TILE MARKER TILE MARKER [TILE MARKER ...]
  route-trip TRIP TRACK LINE DESTINATION TILE MARKER TILE MARKER [TILE MARKER ...]
  derive-track LINKED_TRIP NAME            set-track NAME NEW
  append-path TRACK TILE OBJECT SLOT       remove-path TRACK INDEX
  insert-path TRACK INDEX TILE OBJECT SLOT
  replace-path TRACK INDEX TILE OBJECT SLOT
  remove-track NAME                        assign-track TRIP TRACK
  track-trip NAME LINE DESTINATION TRACK   collect-stops TRIP
  track-stop TRIP TILE MARKER [ENTRY]      remove-track-stop TRIP INDEX
  insert-track-stop TRIP INDEX TILE MARKER [ENTRY]
  replace-track-stop TRIP INDEX TILE MARKER [ENTRY]
  import-group SOURCE [ALIAS]              group NAME weighted|depot [HOF]
  set-group NAME NEW HOF                   remove-group NAME
  clear-group NAME                         remove-member GROUP INDEX
  member GROUP FILE WEIGHT                 replace-member GROUP INDEX FILE WEIGHT
  depot-bus GROUP FILE NUMBER [PLATE [PAINT [FIRST [LAST]]]]
  replace-bus GROUP INDEX FILE NUMBER [PLATE [PAINT [FIRST [LAST]]]]

DAYS accepts a mask or comma-separated mon..sun, holiday, weekdays, weekend,
daily, all, term and break. The timetable service day extends beyond 24:00.
AI paths are relative to the game root. Depot dates use YYYYMMDD or -.
)";
}

} // namespace openbus::timetable
