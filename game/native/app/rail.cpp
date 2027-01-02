#include "rail.hpp"

#include "assets/rail.hpp"
#include "data_reader.hpp"
#include "landscape.hpp"
#include "navigation/catalog.hpp"
#include "navigation/service_day.hpp"
#include "timetable/ai.hpp"
#include "world/rail.hpp"

#include <algorithm>
#include <charconv>
#include <limits>
#include <numbers>
#include <sstream>

namespace openbus::app {
namespace {
using Index = std::size_t;
using Id = std::uint32_t;
using Day = std::chrono::sys_days;
using world::RailLine;
using world::RailMotion;

std::string trim(std::string x) {
  auto first = x.find_first_not_of(" \t\r");
  if (first == x.npos)
    return {};
  return x.substr(first, x.find_last_not_of(" \t\r") - first + 1);
}

struct Choice {
  std::string file;
  unsigned weight{};
};

using Groups = std::map<std::string, std::vector<Choice>>;

void read_groups(Groups &groups, const fs::path &file) {
  if (file.empty())
    return;
  std::istringstream in(read_text(file));
  std::string line;
  std::vector<Choice> *group = nullptr;
  while (std::getline(in, line)) {
    if (line.starts_with('[')) {
      group = nullptr;
      if (key(trim(line)) == "[aigroup_2]") {
        if (!std::getline(in, line))
          break;
        auto name = key(trim(line));
        if (name.empty() || !std::getline(in, line))
          break; // depot or blank
        group = &groups[name];
        group->clear();
      }
      continue;
    }
    if (!group || group->size() >= 4096)
      continue;
    const auto tab = line.find('\t');
    const auto name = trim(line.substr(0, tab));
    const auto ext = key(fs::path(name).extension().string());
    if (name.empty() || name.starts_with("'") ||
        (ext != ".zug" && ext != ".ovh"))
      continue;
    unsigned weight = 1;
    if (tab != line.npos) {
      auto field = trim(line.substr(tab + 1));
      if (!field.empty()) {
        auto result =
            std::from_chars(field.data(), field.data() + field.size(), weight);
        if (result.ec != std::errc{})
          weight = 1;
      }
    }
    if (weight)
      group->push_back({name, std::min(weight, 10000u)});
  }
}

const std::string &pick(const std::vector<Choice> &choices, unsigned &state) {
  unsigned total = 0;
  for (const auto &entry : choices)
    total += entry.weight;
  if (!total)
    throw std::runtime_error("empty rail group");
  state = 1664525u * state + 1013904223u;
  auto choice = (state >> 4) % total;
  for (const auto &entry : choices) {
    if (choice < entry.weight)
      return entry.file;
    choice -= entry.weight;
  }
  throw std::logic_error("rail group weight overflow");
}

struct Attachment {
  fs::path file;
  float offset{}, bogie{};
  bool reversed{};
};

struct Vehicle {
  fs::path file;
  float front{}, back{}, bogie{};
  bool reversed{};
  std::vector<Attachment> parts;
  float length() const { return front - back; }
};

// Choose once per scheduled departure, independent of streaming and scan order.
unsigned car_count(unsigned seed, unsigned departure, bool paired) {
  unsigned x = seed + 0x9e3779b9u * (departure + 1);
  x = (x ^ (x >> 16)) * 0x7feb352du;
  x = (x ^ (x >> 15)) * 0x846ca68bu;
  x ^= x >> 16;
  return 4 + (paired ? 2 * (x % 7) : x % 13);
}

struct Formation {
  std::vector<Vehicle> cars;
  float length{};

  // Keep linked pairs (including shared bogies and gangways) together.
  bool paired = true;

  Formation sized(unsigned count) const {
    if (!count || count == cars.size())
      return *this;
    Formation result;
    const Index stride = paired ? 2 : 1;
    const Index units = cars.size() / stride;
    const Index target = count / stride;
    result.cars.reserve(count);
    // Keep both ends of the authored train. Cycle intermediate coaches,
    // or repeat the complete stock pattern for one- and two-unit sets.
    for (Index i = 0; i < target; ++i) {
      Index member = i % units;
      if (i + 1 == target)
        member = units - 1;
      else if (i && units > 2)
        member = 1 + (i - 1) % (units - 2);
      for (Index j = 0; j < stride; ++j) {
        const auto &car = cars[member * stride + j];
        result.cars.push_back(car);
        result.length += car.length();
      }
    }
    return result;
  }
};

// Some authored units describe two coaches, a joint and four bogies as a
// single chain. The back link from the second coach runs all the way to
// the leading bogie. It is a station offset, not a negative vehicle length.
// Build the complete station table before assigning physical footprints.
std::vector<Vehicle> articulated(const Content &content, const fs::path &file) {
  struct Component {
    fs::path file;
    float station{}, bogie{};
    bool reversed{};
  };
  std::vector<Component> coaches, parts;
  std::set<fs::path> visited;
  auto current = file;
  float distance = 0;
  bool flip = false;
  unsigned returns = 0;
  while (!current.empty()) {
    if (!visited.insert(current).second || visited.size() > 32)
      return {};
    auto link = assets::rail_component(content, current);
    if (!link)
      return {};
    const auto &desc = link->spec;
    const float span = desc.front - desc.back;
    const float centre = distance + (flip ? -desc.back : desc.front);
    distance += span;
    returns += span < 0;
    if (link->visual) {
      // A passenger coach carries two spaced bogies. An attached
      // bogie or gangway has a short wheelbase even if one of its
      // two couplers points to a distant reference.
      const bool body =
          span >= 10 && desc.front > 0 && desc.back < 0 && desc.bogie >= 2.5f;
      (body ? coaches : parts).push_back({current, centre, desc.bogie, flip});
    }
    if (flip)
      break;
    flip = desc.reversed;
    current = desc.couple_back;
  }
  if (!returns || coaches.size() < 2 || parts.size() < 2 * coaches.size() ||
      !(distance >= 20 && distance <= 400))
    return {};
  std::vector<Vehicle> unit;
  // Individual offsets overlap between bodies. Keep the authored total
  // length, splitting at the midpoint between successive coach datums.
  std::sort(coaches.begin(), coaches.end(),
            [](const auto &a, const auto &b) { return a.station < b.station; });
  float start = 0;
  for (Index i = 0; i < coaches.size(); ++i) {
    const auto &car = coaches[i];
    const float end = i + 1 < coaches.size()
                          ? (car.station + coaches[i + 1].station) * .5f
                          : distance;
    const float before = car.station - start, after = end - car.station;
    if (!(before >= car.bogie && after >= car.bogie && end - start <= 40))
      return {};
    unit.push_back({car.file,
                    car.reversed ? after : before,
                    car.reversed ? -before : -after,
                    car.bogie,
                    car.reversed,
                    {}});
    start = end;
  }
  for (const auto &part : parts) {
    if (part.station < 0 || part.station > distance || part.bogie > 2.5f)
      return {};
    const auto near = std::min_element(
        coaches.begin(), coaches.end(), [&](const auto &a, const auto &b) {
          return std::abs(part.station - a.station) <
                 std::abs(part.station - b.station);
        });
    auto &car = unit[Index(near - coaches.begin())];
    const auto offset =
        (near->station - part.station) * (near->reversed ? -1.f : 1.f);
    car.parts.push_back(
        {part.file, offset, part.bogie, part.reversed != near->reversed});
  }
  return unit;
}

struct Stock {
  const Content &content;
  Groups groups;
  std::map<fs::path, std::optional<assets::RailSpec>> cache;
  std::map<fs::path, std::vector<Vehicle>> assemblies;

  const assets::RailSpec *spec(const fs::path &file) {
    auto [at, added] = cache.try_emplace(file);
    if (added)
      at->second = assets::rail_spec(content, file);
    return at->second ? &*at->second : nullptr;
  }
  bool includes_rails(const std::vector<Choice> &choices) {
    for (const auto &entry : choices) {
      if (key(fs::path(entry.file).extension().string()) == ".zug")
        return true;
      const auto file = content.find(entry.file);
      if (!file.empty() && spec(file))
        return true;
    }
    return false;
  }
  void unit(Formation &train, const std::string &name, bool reversed,
            unsigned &state) {
    auto group = groups.find(key(name));
    const auto file = content.require(
        group == groups.end() ? name : pick(group->second, state));
    std::vector<Vehicle> unit;
    std::set<fs::path> visited;
    auto current = file;
    auto *desc = spec(file);
    bool flip = false;
    for (;;) {
      if (!desc) {
        auto [it, added] = assemblies.try_emplace(file);
        if (added)
          it->second = articulated(content, file);
        if (it->second.empty())
          throw std::runtime_error("missing rail specification for " +
                                   current.filename().string());
        unit = it->second;
        break;
      }
      // The reversed car uses its back coupling for this link.
      // It can legitimately name the same OVH again, as on BR275.
      if ((!flip && !visited.insert(current).second) || unit.size() >= 32)
        throw std::runtime_error("cyclic rail attachment");
      const float bogie = std::clamp(
          desc->bogie, .1f, std::max(.1f, std::min(desc->front, -desc->back)));
      unit.push_back({current, desc->front, desc->back, bogie, flip, {}});
      if (flip || desc->couple_back.empty())
        break;
      current = desc->couple_back;
      flip = desc->reversed;
      desc = spec(current);
    }
    if (reversed) {
      std::reverse(unit.begin(), unit.end());
      for (auto &car : unit)
        car.reversed = !car.reversed;
    }
    train.paired &= unit.size() == 2;
    for (const auto &car : unit) {
      train.length += car.length();
      if (train.cars.size() >= 128 || !(train.length <= 2000))
        throw std::runtime_error("excessive formation length");
      train.cars.push_back(car);
    }
  }
  Formation load(const std::vector<Choice> &choices, unsigned state) {
    const auto &name = pick(choices, state);
    Formation train;
    if (key(fs::path(name).extension().string()) == ".ovh")
      unit(train, name, false, state);
    else {
      std::istringstream in(read_text(content.require(name)));
      std::string line;
      while (std::getline(in, line)) {
        auto vehicle = trim(line);
        if (vehicle.empty() || vehicle.starts_with("'"))
          continue;
        if (!std::getline(in, line))
          throw std::runtime_error("missing formation direction");
        auto flag = trim(line);
        if (flag != "0" && flag != "1")
          throw std::runtime_error("invalid formation direction");
        unit(train, vehicle, flag == "1", state);
      }
    }
    if (train.cars.empty())
      throw std::runtime_error("empty formation " + name);
    return train;
  }
};

struct RailTile {
  std::vector<world::Path> paths;
  std::vector<world::Stop> stops;
};
struct Geometry {
  Landscape &scene;
  std::map<Index, RailTile> tiles;

  const RailTile &tile(Index index) {
    auto [at, fresh] = tiles.try_emplace(index);
    if (!fresh || index >= scene.map.tiles.size() ||
        scene.map.tiles[index].terrain.empty())
      return at->second;
    auto &data = at->second;
    const auto copy = [&](const world::Tile &source) {
      for (const auto &path : source.paths)
        if (path.kind == 2)
          data.paths.push_back(path);
      data.stops = source.stops;
    };
    if (auto local = scene.loaded.find(index); local != scene.loaded.end())
      copy(local->second.tile);
    else
      copy(scene.loader.load(index));
    return data;
  }

  RailLine track(const fs::path &file) {
    data::Reader reader(file);
    std::string tag;
    std::vector<world::RailEntry> entries;
    while (reader.tag(tag)) {
      if (tag != "[track_entry]")
        continue;
      const auto id = reader.integer();
      const auto slot = reader.integer<int>();
      const auto index = reader.integer();
      reader.text(); // old tile-local path ordinal
      const auto length = reader.number();
      const auto &paths = tile(index).paths;
      const auto at =
          std::find_if(paths.begin(), paths.end(), [&](const auto &p) {
            return p.object_id == id && p.index == slot;
          });
      if (at == paths.end())
        reader.fail("missing rail object " + std::to_string(id) + "." +
                    std::to_string(slot));
      if (entries.size() >= 50000)
        reader.fail("too many rail entries");
      entries.push_back({&*at, scene.origins.at(index), length});
    }
    return RailLine::build(entries);
  }

  void locate(const RailLine &track, world::RailCall &call, Id marker,
              Index index) {
    // Old TTPs can retain a previous cumulative station, and even an
    // obsolete tile number. The formal ID is still unique on the map.
    const auto find = [&](Index id) -> const world::Stop * {
      for (const auto &stop : tiles.at(id).stops)
        if (stop.id == marker)
          return &stop;
      return nullptr;
    };
    tile(index);
    const auto *stop = find(index);
    if (!stop)
      for (const auto &[id, _] : tiles)
        if ((stop = find(id))) {
          index = id;
          break;
        }
    if (!stop)
      return;
    const auto target = scene.origins.at(index) + stop->position;
    const auto yaw = stop->heading * std::numbers::pi_v<float> / 180;
    const Point3 facing{std::sin(yaw), 0, std::cos(yaw)};
    float nearest = 16;
    for (const auto &section : track.sections)
      for (Index j = 1; j < section.points.size(); ++j) {
        const auto &a = section.points[j - 1];
        const auto &b = section.points[j];
        auto dir = b.point - a.point;
        dir.y = 0;
        const auto size = length(dir);
        if (!(size > .001f))
          continue;
        dir = dir / size;
        const auto u = std::clamp(dot(target - a.point, dir) / size, 0.f, 1.f);
        const auto delta = target - (a.point + (b.point - a.point) * u);
        const auto gap = std::hypot(delta.x, delta.z);
        const auto alignment = dot(dir, facing);
        const auto offset = dot(delta, {dir.z, 0, -dir.x});
        if (gap >= nearest || std::abs(delta.y) > 6 || std::abs(offset) > 6 ||
            std::abs(alignment) < .7f)
          continue;
        const auto position = std::lerp(a.distance, b.distance, u);
        for (const auto &range : section.mapping) {
          if (position < range.from || position > range.to)
            continue;
          nearest = gap;
          call.distance = range.offset + range.declared *
                                             (position - range.from) /
                                             (range.to - range.from);
          call.side = std::abs(offset) > .7f
                          ? (offset > 0 ? 1 : -1)
                          : (stop->side ? -1 : 1) * (alignment > 0 ? 1 : -1);
          if (!stop->name.empty())
            call.name = stop->name;
          break;
        }
      }
  }
};

struct Profile {
  std::string track;
  std::vector<world::RailCall> calls;
  struct Marker {
    Id id;
    Index tile;
  };
  std::vector<Marker> markers;
  bool reversed{};
  float duration{};
};

Profile profile(const navigation::Trip &trip,
                const std::shared_ptr<const TimetableData> &tt) {
  const auto file = tt->file(trip.name + ".ttp");
  data::Reader in(file);
  std::string tag;
  Profile result;
  Index number = 0;
  while (in.tag(tag)) {
    if (tag == "[trip]")
      result.track = in.text();
    else if (tag == "[trainreverse]")
      result.reversed = true;
    else if (tag == "[station]") {
      const auto id = in.integer();
      in.text(); // track entry
      const auto name = in.text();
      const auto index = in.integer();
      in.text(); // lateral offset
      const auto distance = in.number();
      if (result.calls.size() >= 4096)
        in.fail("excessive rail station count");
      result.calls.push_back({distance, 10, name, 0});
      result.markers.push_back({id, index});
    } else if (tag == "[profile]" && number++ == trip.profile) {
      in.text();
      result.duration = in.seconds();
      break;
    }
  }
  if (result.track.empty() ||
      !(result.duration > 0 && result.duration <= 86400))
    in.fail("invalid rail profile or missing track");
  ScheduleSelection selection;
  selection.timetable = tt;
  selection.profile = trip.profile;
  const auto schedule = Schedule::load(file, selection);
  if (schedule.stops.size() != result.calls.size())
    in.fail("mixed rail stop formats");
  for (Index i = 0; i < schedule.stops.size(); ++i) {
    const auto &stop = schedule.stops[i];
    result.calls[i].dwell =
        stop.stopping == 2
            ? 0.f
            : std::clamp(stop.departure - stop.arrival, 10.f, 180.f);
  }
  return result;
}

struct Plan {
  const RailLine *track{};
  Formation formation;
  RailMotion motion;
  bool reversed{};
};

struct Departure {
  const navigation::Line *line;
  const navigation::Tour *tour;
  const navigation::Trip *trip;
  const Plan *plan;
  Index tour_id, trip_id;
  Id id;
};

struct Candidate {
  const Departure *run;
  RailMotion::State state;
  float distance;
};

void publish(const Candidate &candidate, ScheduledTrain &train,
             std::vector<world::Agent> &bodies) {
  const auto &[run, state, distance] = candidate;
  const auto &plan = *run->plan;
  const auto &section = plan.track->sections[state.section];
  train.id = run->id;
  train.service = run->line->name;
  train.line = run->trip->line.empty() ? train.service : run->trip->line;
  train.group = run->tour->group;
  train.trip_name = run->trip->name;
  train.tour = run->tour_id;
  train.trip = run->trip_id;
  train.destination = run->trip->destination;
  train.speed = state.speed;
  train.braking = state.braking;
  train.stopped = state.speed < .05f;
  train.stop = state.stop;
  train.doors = state.doors;
  if (state.stop < plan.motion.visits.size()) {
    const auto &visit = plan.motion.visits[state.stop];
    train.next_stop = visit.name;
    train.platform = visit.side;
  } else {
    train.next_stop.clear();
    train.platform = 0;
  }
  const bool reverse = plan.reversed != bool(state.section % 2);
  const auto &cars = plan.formation.cars;
  train.cars.resize(cars.size());
  float head = state.distance;
  for (Index i = 0; i < cars.size(); ++i) {
    const Index member = reverse ? cars.size() - 1 - i : i;
    const auto &model = cars[member];
    auto &car = train.cars[i];
    car.vehicle = model.file;
    car.length = model.length();
    car.reversed = model.reversed != reverse;
    const float centre = head - (car.reversed ? -model.back : model.front);
    const auto pose = section.pose(centre, model.bogie);
    car.direction = pose.vector({0, 0, 1});
    car.transform = car.reversed ? pose * Mat4::scale({-1, 1, -1}) : pose;
    car.parts.resize(model.parts.size());
    for (Index j = 0; j < model.parts.size(); ++j) {
      const auto &item = model.parts[j];
      auto &part = car.parts[j];
      part.vehicle = item.file;
      part.reversed = item.reversed != car.reversed;
      const float station = centre + item.offset * (car.reversed ? -1.f : 1.f);
      const auto local = section.pose(station, item.bogie);
      part.transform = part.reversed ? local * Mat4::scale({-1, 1, -1}) : local;
    }
    car.headlights = !i;
    car.taillights = i + 1 == cars.size();
    // The collision body uses the midpoint between couplers. Its
    // velocity follows the train even if the OVH faces backwards.
    auto body = pose;
    const float offset =
        .5f * (model.front + model.back) * (car.reversed ? -1.f : 1.f);
    body = body * Mat4::translation({0, 0, offset});
    bodies.push_back(
        {run->id + Id(member), 3, body, state.speed, car.length, 2.8f});
    head -= car.length;
  }
}
} // namespace

struct RailTimetable::Data {
  using PlanKey = std::tuple<std::string, Index, std::string, Index, unsigned>;
  std::map<std::string, RailLine> tracks;
  std::map<PlanKey, Plan> plans;
  std::vector<Departure> runs;
  std::vector<ScheduledTrain> published;
  std::vector<world::Agent> bodies;
  std::vector<world::RailRequest> requests;
  std::vector<Candidate> nearby;
  std::vector<std::pair<const Departure *, double>> active;
  Index limit{};
  float radius{};
  Day date{};
  double last_scan = std::numeric_limits<double>::infinity();

  void index(const Content &content, const fs::path &folder,
             const Options &options, const navigation::Catalog &catalog,
             Landscape &scene, std::vector<std::string> &warnings) {
    limit = std::min<Index>(16, options.trains);
    if (!limit)
      return;
    date = Day(options.date);
    radius = std::max(80.f, options.range);
    Stock stock{content, {}, {}, {}};
    std::set<std::string> reported;
    const auto report = [&](std::string warning) {
      if (reported.insert(warning).second)
        warnings.push_back(std::move(warning));
    };
    read_groups(stock.groups, content.find(folder, "ailists.cfg"));
    if (options.selection.service_date)
      for (const auto &layer :
           active_chrono(folder, *options.selection.service_date))
        read_groups(stock.groups,
                    content.find(layer.folder, "ailists_#upd.cfg"));
    if (catalog.timetable->ai)
      for (const auto &group : catalog.timetable->ai->groups) {
        auto &choices = stock.groups[key(group.name)];
        choices.clear();
        for (const auto &member : group.members) {
          const auto ext = key(fs::path(member.file).extension().string());
          if ((ext == ".zug" || ext == ".ovh") &&
              !content.find(member.file).empty())
            choices.push_back({member.file, member.weight});
        }
      }
    Geometry geometry{scene, {}};
    unsigned departure = 0;
    for (const auto &line : catalog.lines)
      for (Index t = 0; t < line.tours.size(); ++t) {
        const auto &tour = line.tours[t];
        const auto group = stock.groups.find(key(tour.group));
        if (group == stock.groups.end() || !stock.includes_rails(group->second))
          continue;
        std::optional<Formation> formation;
        try {
          formation =
              stock.load(group->second, options.seed + Id(t) * 2654435761u);
        } catch (const std::runtime_error &e) {
          report(tour.group + " formation, " + e.what());
          continue;
        }
        for (Index i = 0; i < tour.trips.size(); ++i) {
          const auto &trip = tour.trips[i];
          if (!trip.available)
            continue;
          const unsigned count =
              options.authored_train_lengths
                  ? 0
                  : car_count(options.seed, departure++, formation->paired);
          const auto key =
              PlanKey{trip.name, trip.profile, tour.group, t, count};
          auto [pos, fresh] = plans.try_emplace(key);
          auto &plan = pos->second;
          if (fresh)
            try {
              auto info = profile(trip, catalog.timetable);
              auto at = tracks.find(info.track);
              if (at == tracks.end()) {
                auto line = geometry.track(
                    catalog.timetable->file(info.track + ".ttr"));
                at = tracks.emplace(info.track, std::move(line)).first;
              }
              for (Index j = 0; j < info.calls.size(); ++j) {
                auto &stop = info.calls[j];
                const auto &marker = info.markers[j];
                geometry.locate(at->second, stop, marker.id, marker.tile);
              }
              auto stock_count = count;
              plan.formation = formation->sized(stock_count);
              // Short tracks must fit the whole train on each reversal.
              while (stock_count > 4 &&
                     (plan.formation.length > 2000 ||
                      std::ranges::any_of(at->second.sections,
                                          [&](const auto &section) {
                                            return section.length() <=
                                                   plan.formation.length + 1;
                                          }))) {
                stock_count -= formation->paired ? 2u : 1u;
                plan.formation = formation->sized(stock_count);
              }
              plan.motion = RailMotion::plan(at->second, plan.formation.length,
                                             info.duration, info.calls);
              plan.track = &at->second;
              plan.reversed = info.reversed;
            } catch (const std::exception &e) {
              report(trip.name + " rail service, " + e.what());
            }
          if (!plan.track)
            continue;
          if (runs.size() >= 100000)
            throw std::runtime_error("too many scheduled trains");
          const auto id = 0xc0000000u + Id(runs.size()) * 128u;
          runs.push_back({&line, &tour, &trip, &plan, t, i, id});
        }
      }
  }

  void step(const navigation::Calendar &calendar, double clock, Point3 observer,
            Landscape &scene) {
    if (std::floor(clock) != last_scan) {
      last_scan = std::floor(clock);
      active.clear();
      for (const auto &run : runs) {
        const auto at = run.trip->departure;
        const auto span = navigation::service_time(
            clock, at, at + run.plan->motion.duration, 60, 60);
        if (span &&
            calendar.valid(run.tour->days, date + std::chrono::days{span->day}))
          active.emplace_back(&run, clock - span->elapsed);
      }
    }
    requests.clear();
    bodies.clear();
    nearby.clear();
    for (const auto &[run, start] : active) {
      const auto &plan = *run->plan;
      const float elapsed = float(clock - start);
      for (const auto &gate : plan.motion.gates)
        if (elapsed >= gate.enter - 60 && elapsed <= gate.exit + 60 &&
            requests.size() < 4096)
          requests.push_back({gate.object, gate.signal, gate.enter - elapsed,
                              gate.exit - elapsed});
      if (elapsed < 0 || elapsed > plan.motion.duration)
        continue;
      const auto state = plan.motion.at(elapsed);
      const auto &track = plan.track->sections[state.section];
      const auto centre =
          track.sample(state.distance - plan.formation.length * .5f).point;
      const auto delta = centre - observer;
      const float range = radius + plan.formation.length * .5f;
      if (dot(delta, delta) > range * range)
        continue;
      if (!scene.tile_at(centre) &&
          !scene.tile_at(track.sample(state.distance).point) &&
          !scene.tile_at(
              track.sample(state.distance - plan.formation.length).point))
        continue;
      nearby.push_back({run, state, dot(delta, delta)});
    }
    std::sort(nearby.begin(), nearby.end(), [](const auto &a, const auto &b) {
      return a.distance == b.distance ? a.run->id < b.run->id
                                      : a.distance < b.distance;
    });
    published.resize(std::min(limit, nearby.size()));
    for (Index i = 0; i < published.size(); ++i)
      publish(nearby[i], published[i], bodies);
    scene.traffic.set_rail(bodies, requests);
  }
};

RailTimetable::RailTimetable() : data(std::make_unique<Data>()) {}
RailTimetable::~RailTimetable() = default;

void RailTimetable::load(const Content &content, const fs::path &folder,
                         const Options &options,
                         const navigation::Catalog &catalog, Landscape &scene,
                         std::vector<std::string> &warnings) {
  data = std::make_unique<Data>();
  data->index(content, folder, options, catalog, scene, warnings);
}

void RailTimetable::step(const navigation::Calendar &calendar, double clock,
                         Point3 observer, Landscape &scene) {
  data->step(calendar, clock, observer, scene);
}

const std::vector<ScheduledTrain> &RailTimetable::trains() const {
  return data->published;
}

std::vector<RailModelFile> RailTimetable::approaching(Point3 observer) const {
  // Reuse the service scan. Sample the same track without requesting any
  // terrain or modifying the active set, including during a clock seek.
  std::vector<RailModelFile> result;
  constexpr std::size_t limit = 24;
  const auto add = [&](const fs::path &file, bool attachment) {
    if (result.size() < limit && !file.empty() &&
        std::ranges::none_of(result, [&](const RailModelFile &model) {
          return model.file == file && model.attachment == attachment;
        }))
      result.push_back({file, attachment});
  };
  for (const auto &[run, start] : data->active) {
    const auto &plan = *run->plan;
    const auto elapsed = static_cast<float>(data->last_scan - start);
    if (elapsed < -8 || elapsed > plan.motion.duration)
      continue;
    const auto state = plan.motion.at(std::max(0.f, elapsed));
    const auto &track = plan.track->sections[state.section];
    const auto centre =
        track.sample(state.distance - plan.formation.length * .5f).point;
    const auto delta = centre - observer;
    const float range = data->radius + 240.f + plan.formation.length * .5f;
    if (dot(delta, delta) > range * range)
      continue;
    for (const auto &car : plan.formation.cars) {
      add(car.file, false);
      for (const auto &part : car.parts)
        add(part.file, true);
    }
    if (result.size() == limit)
      break;
  }
  return result;
}

} // namespace openbus::app
