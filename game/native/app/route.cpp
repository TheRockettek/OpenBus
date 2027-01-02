#include "route.hpp"

#include "data_reader.hpp"
#include "editor/project.hpp"
#include "passengers/demand.hpp"

#include <limits>
#include <numbers>
#include <span>

namespace openbus::app {
namespace {
using Key = std::pair<std::uint32_t, std::uint32_t>;
using Segments = std::vector<LegPath>;
struct Link {
  StationLink info;
  Segments entries;
};

bool same_lane(const LegPath &a, const LegPath &b) {
  return a.object == b.object && a.slot == b.slot && a.tile == b.tile;
}

// Map editors may split a road without rebuilding every link which shared
// the lane. Only reuse explicitly overlapping references of adjacent links.
void reconcile(StationLink &before, Segments &a, StationLink &after,
               Segments &b) {
  if (before.last >= a.size() || after.first >= b.size())
    return;
  const auto &first = b.front();
  if (after.first == 0 && first.length > 0 &&
      after.along_start > first.length + .5f) {
    // The second leg starts partway along the first leg's continuation.
    for (std::size_t j = before.last + 1; j < a.size(); ++j) {
      if (!same_lane(a[j], first))
        continue;
      const auto approach = std::span(a).subspan(before.last, j - before.last);
      b.insert(b.begin(), approach.begin(), approach.end());
      after.last += j - before.last;
      after.along_start = before.along_end;
      after.lateral_start = before.lateral_end;
      return;
    }
  } else if (after.first > 0 && before.last + 1 == a.size() &&
             same_lane(a.back(), first)) {
    // The arrival distance still spans two or more shorter lanes. Check
    // the sum against the departure offset before extending the leg.
    float distance = after.along_start;
    for (std::size_t j = 0; j < after.first; ++j)
      distance += b[j].length;
    if (std::abs(distance - before.along_end) > .5f)
      return;
    const auto continuation = std::span(b).subspan(1, after.first);
    a.insert(a.end(), continuation.begin(), continuation.end());
    before.last += after.first;
    before.along_end = after.along_start;
    before.lateral_end = after.lateral_start;
  }
}

// StnLink entries enumerate a physical path in a map object or spline. This
// information is distinct from the accumulated distances in the timetable.
std::vector<Segments> entries(const Schedule &schedule, const fs::path &source,
                              std::vector<StationLink> &links,
                              unsigned *skipped_links) {
  std::vector<Segments> legs(schedule.stops.size());
  links.assign(legs.size(), {});
  if (legs.size() < 2)
    return legs;
  // TTR station ordinals are local to a trip. Reuse the platform lane
  // at each boundary so incoming and outgoing guides can both project
  // the marker even when the previous region has streamed out.
  std::vector<bool> legacy(legs.size());
  for (const auto &track : schedule.tracks) {
    if (track.first_stop >= legs.size() ||
        track.stations.size() > legs.size() - track.first_stop)
      throw std::invalid_argument("legacy track outside the selected schedule");
    std::size_t copied = 0;
    for (std::size_t j = 1; j < track.stations.size(); ++j) {
      const auto i = track.first_stop + j;
      const auto &a = track.stations[j - 1];
      const auto &b = track.stations[j];
      legacy[i] = true;
      if (a.entry > b.entry || b.entry >= track.paths.size())
        continue;
      const auto count = b.entry - a.entry + 1;
      // Bound expansion even on a malformed list cycling backwards.
      copied += count;
      if (copied > track.paths.size() + track.stations.size())
        throw std::runtime_error("invalid legacy track order");
      links[i] = {schedule.stops[i].distance - schedule.stops[i - 1].distance,
                  a.lateral,
                  b.lateral,
                  a.along,
                  b.along,
                  0,
                  count - 1};
      for (const auto &lane : std::span(track.paths).subspan(a.entry, count))
        legs[i].push_back({lane.object, lane.slot, lane.tile, lane.length});
    }
  }
  if (source.empty())
    return legs;
  std::set<Key> wanted;
  for (std::size_t i = 1; i < legs.size(); ++i)
    if (!legacy[i])
      wanted.emplace(schedule.stops[i - 1].object_id,
                     schedule.stops[i].object_id);
  if (wanted.empty())
    return legs;
  std::map<Key, Link> paths;
  const auto read_links = [&](const fs::path &file) {
    data::Reader reader(file);
    Link *current = nullptr;
    // Export can leave an unresolved link blank without losing the trip.
    // Never join the pieces on either side of an invalid tile reference.
    const auto index = [&]() -> std::size_t {
      if (!skipped_links)
        return reader.integer();
      const auto value = reader.integer<std::int64_t>();
      if (value > std::numeric_limits<std::uint32_t>::max())
        reader.fail("station link index too large");
      if (value >= 0)
        return static_cast<std::size_t>(value);
      if (current) {
        ++*skipped_links;
        current->entries.clear();
        current = nullptr;
      }
      return 0;
    };
    std::string tag;
    while (reader.tag(tag)) {
      if (tag == "[stnlink]") {
        const float length = reader.number();
        const auto a = reader.integer(), b = reader.integer();
        const auto k = Key{a, b};
        current =
            wanted.contains(k) && !paths.contains(k) ? &paths[k] : nullptr;
        if (current) {
          // TTTStnLink (0072a4c0). A stop may lie partway along a
          // shared path, even inside a link with several track entries.
          const StationLink info{length,          reader.number(),
                                 reader.number(), reader.number(),
                                 reader.number(), index(),
                                 index()};
          if (current)
            current->info = info;
        }
      } else if (current && tag == "[stnlink_entry]") {
        if (current->entries.size() >= 100000)
          reader.fail("excessive station path count");
        const LegPath entry{reader.integer(), reader.integer<int>(), index(),
                            reader.number()};
        if (current)
          current->entries.push_back(entry);
      }
    }
  };
  // Consume exactly the files and precedence used for these stop distances.
  // An overlay may replace one leg while inheriting others from the base.
  if (schedule.timetable) {
    for (const auto &file : schedule.timetable->link_lists) {
      read_links(file);
      if (paths.size() == wanted.size())
        break;
    }
  } else if (const auto file = data::sibling(source, "StnLinks.cfg", true);
             !file.empty()) {
    read_links(file);
  }
  for (std::size_t i = 1; i < legs.size(); ++i) {
    if (legacy[i])
      continue;
    auto p = paths.find(
        {schedule.stops[i - 1].object_id, schedule.stops[i].object_id});
    if (p != paths.end()) {
      links[i] = p->second.info;
      legs[i] = p->second.entries;
    }
    if (i > 1 && !legacy[i - 1])
      reconcile(links[i - 1], legs[i - 1], links[i], legs[i]);
  }
  // Legacy trips may begin after the first track entry or finish before
  // the last. At a terminal, those authored approach and continuation
  // paths can supply the transfer even without a separate StnLinks entry.
  for (std::size_t j = 1; j < schedule.tracks.size(); ++j) {
    const auto &incoming = schedule.tracks[j - 1];
    const auto &outgoing = schedule.tracks[j];
    const auto i = outgoing.first_stop;
    if (!i || incoming.stations.empty() || outgoing.stations.empty() ||
        incoming.first_stop + incoming.stations.size() != i || !legs[i].empty())
      continue;
    const auto &a = incoming.stations.back();
    const auto &b = outgoing.stations.front();
    if (a.entry >= incoming.paths.size() || b.entry >= outgoing.paths.size())
      continue;
    const auto same = [](const auto &x, const auto &y) {
      return x.object == y.object && x.slot == y.slot && x.tile == y.tile;
    };
    const auto assign = [&](std::span<const LegacyTrack::Path> paths) {
      if (paths.empty() || (paths.size() == 1 && b.along <= a.along))
        return;
      float distance = b.along - a.along;
      for (const auto &path : paths.first(paths.size() - 1))
        distance += path.length;
      if (!(distance > 0))
        return;
      links[i] = {distance, a.lateral, b.lateral,       a.along,
                  b.along,  0,         paths.size() - 1};
      for (const auto &path : paths)
        legs[i].push_back({path.object, path.slot, path.tile, path.length});
    };
    for (auto p = b.entry + 1; p > 0; --p) {
      const auto first = p - 1;
      if (same(incoming.paths[a.entry], outgoing.paths[first])) {
        assign(std::span(outgoing.paths).subspan(first, b.entry - first + 1));
        break;
      }
    }
    if (!legs[i].empty())
      continue;
    for (auto last = a.entry; last < incoming.paths.size(); ++last)
      if (same(incoming.paths[last], outgoing.paths[b.entry])) {
        assign(std::span(incoming.paths).subspan(a.entry, last - a.entry + 1));
        break;
      }
  }
  return legs;
}

float horizontal(Point3 a, Point3 b) {
  return std::hypot(a.x - b.x, a.z - b.z);
}

// A revised junction can retain its object ID while changing the meaning
// of individual path slots. Use both adjoining links to constrain any
// repair. No graph search leaves this object or substitutes a spline.
struct End {
  Point3 position, heading;
  bool connects(const End &next) const {
    return horizontal(position, next.position) <= .65f &&
           std::abs(position.y - next.position.y) <= .45f &&
           dot(heading, next.heading) >= .6f;
  }
};

struct Passage {
  End start, end;
  LegPath ref;
  bool marker{};
};

Point3 travel(const world::Path &path, std::size_t i) {
  return path.points[path.direction == 1 ? path.points.size() - i - 1 : i];
}
End endpoint(const world::Path &path, Point3 origin, bool first) {
  const auto index = first ? 0 : path.points.size() - 2;
  const auto a = travel(path, index), b = travel(path, index + 1);
  return {origin + (first ? a : b), normalized(b - a)};
}

void restore_crossing(const std::map<std::size_t, Region> &regions,
                      const Stand &stand, StationLink &arrival, Segments &a,
                      StationLink &departure, Segments &b) {
  if (!stand.located || a.size() < 2 || b.size() < 2 ||
      arrival.last != a.size() - 1 || departure.first != 0 ||
      !same_lane(a.back(), b.front()) ||
      std::abs(arrival.along_end - departure.along_start) > .2f)
    return;
  const auto owner = a.back();
  auto inside = [&](const LegPath &lane) {
    return owner.object == lane.object && owner.tile == lane.tile;
  };
  std::size_t begin = a.size(), end = 0;
  while (begin && inside(a[begin - 1]))
    --begin;
  while (end < b.size() && inside(b[end]))
    ++end;
  if (!begin || end == b.size() || begin <= arrival.first ||
      end > departure.last || a.size() - begin + end < 4)
    return;
  auto tile = regions.find(owner.tile);
  if (tile == regions.end())
    return;
  const auto &region = tile->second;
  const auto anchor = [&](const LegPath &ref,
                          bool first) -> std::optional<End> {
    auto where = regions.find(ref.tile);
    if (where == regions.end())
      return {};
    for (const auto &path : where->second.tile.paths)
      if (path.object_id == ref.object && path.index == ref.slot &&
          path.kind == 0 && path.direction != 2 && path.points.size() >= 2)
        return endpoint(path, where->second.origin, first);
    return {};
  };
  const auto incoming = anchor(a[begin - 1], false),
             outgoing = anchor(b[end], true);
  if (!incoming || !outgoing)
    return;

  const auto heading = stand.stop.heading * std::numbers::pi_v<float> / 180.f;
  const Point3 forward{std::sin(heading), 0, std::cos(heading)};
  const float target = arrival.along_end;
  std::vector<Passage> lanes;
  for (const auto &path : region.tile.paths) {
    if (path.object_id != owner.object || path.spline || path.kind != 0 ||
        path.direction == 2 || path.points.size() < 2)
      continue;
    if (lanes.size() >= 256)
      return;
    bool fits = false;
    float along = 0;
    for (std::size_t i = 1; i < path.points.size(); ++i) {
      const auto p = travel(path, i - 1), q = travel(path, i);
      const float distance = horizontal(p, q);
      if (distance > .001f && target >= along && target <= along + distance) {
        const auto point =
            region.origin + p + (q - p) * ((target - along) / distance);
        const auto offset = point - stand.position;
        fits = horizontal(point, stand.position) <= 6 &&
               std::abs(offset.y) < 1.5f &&
               std::abs(dot(offset, forward)) < 2 &&
               dot(normalized(q - p), forward) > .85f;
      }
      along += distance;
    }
    if (along > .001f)
      lanes.push_back({endpoint(path, region.origin, true),
                       endpoint(path, region.origin, false),
                       {owner.object, path.index, owner.tile, along},
                       fits});
  }
  if (lanes.empty())
    return;
  // Keep every usable authored chain, including joins with small errors.
  End previous = *incoming;
  auto valid = [&](const LegPath &ref) {
    auto at = std::find_if(lanes.begin(), lanes.end(), [&](const auto &lane) {
      return lane.ref.slot == ref.slot;
    });
    if (at == lanes.end() ||
        horizontal(previous.position, at->start.position) > 3)
      return false;
    previous = at->end;
    return true;
  };
  if (std::ranges::all_of(std::span(a).subspan(begin), valid) &&
      std::ranges::all_of(std::span(b).subspan(1, end - 1), valid) &&
      horizontal(previous.position, outgoing->position) <= 3)
    return;

  // Keep only an unambiguous simple directed chain with exactly one
  // station at the recorded distance on the correct carriageway.
  std::vector<bool> used(lanes.size());
  Segments chain, found;
  std::size_t marker = 0, visits = 0;
  bool ambiguous = false;
  const auto search = [&](auto &&self, const End &here,
                          std::optional<std::size_t> stop) -> void {
    if (++visits > 4096 || chain.size() > 32) {
      ambiguous = true;
      return;
    }
    if (here.connects(*outgoing) && stop) {
      if (!found.empty())
        ambiguous = true;
      else {
        found = chain;
        marker = *stop;
      }
      return;
    }
    for (std::size_t i = 0; i < lanes.size() && !ambiguous; ++i) {
      const auto &lane = lanes[i];
      if (used[i] || (lane.marker && stop) || !here.connects(lane.start))
        continue;
      used[i] = true;
      chain.push_back(lane.ref);
      self(self, lane.end,
           lane.marker ? std::optional(chain.size() - 1) : stop);
      chain.pop_back();
      used[i] = false;
    }
  };
  search(search, *incoming, {});
  if (ambiguous || found.empty())
    return;
  const auto head = std::span(found).first(marker + 1),
             tail = std::span(found).subspan(marker);
  a.resize(begin);
  a.insert(a.end(), head.begin(), head.end());
  arrival.last = a.size() - 1;
  const auto continuation = std::span(b).subspan(end);
  Segments next(tail.begin(), tail.end());
  next.insert(next.end(), continuation.begin(), continuation.end());
  b = std::move(next);
  departure.last = departure.last - end + tail.size();
}

const world::Path *referenced_path(const std::map<std::size_t, Region> &regions,
                                   const LegPath &ref) {
  const auto region = regions.find(ref.tile);
  if (region == regions.end())
    return nullptr;
  const world::Path *found = nullptr;
  for (const auto &path : region->second.tile.paths)
    if (path.object_id == ref.object && path.index == ref.slot &&
        path.points.size() >= 2) {
      if (found)
        return nullptr;
      found = &path;
    }
  return found;
}

const world::Path *motor_path(const std::map<std::size_t, Region> &regions,
                              const LegPath &ref) {
  const auto *path = referenced_path(regions, ref);
  return path && path->kind == 0 && path->direction != 2 ? path : nullptr;
}

bool has_motor_path(const std::map<std::size_t, Region> &regions,
                    const LegPath &ref) {
  const auto region = regions.find(ref.tile);
  return region != regions.end() &&
         std::ranges::any_of(region->second.tile.paths, [&](const auto &path) {
           return path.object_id == ref.object && path.index == ref.slot &&
                  path.kind == 0 && path.points.size() >= 2;
         });
}

// Repair an interior stale track entry only between directed, existing
// neighbour lanes. All replacement points come from actual map paths.
void repair_track_entry(const std::map<std::size_t, Region> &regions,
                        StationLink &link, Segments &leg) {
  if (link.first >= link.last || link.last >= leg.size())
    return;
  for (std::size_t i = link.first + 1; i < link.last; ++i) {
    const auto before = leg[i - 1], original = leg[i];
    if (!regions.contains(original.tile))
      continue;
    const auto *a = motor_path(regions, before);
    const auto *old = motor_path(regions, original);
    if (!a || (!old && has_motor_path(regions, original)))
      continue;
    std::size_t next = i + 1;
    auto *b = motor_path(regions, leg[next]);
    // Adjacent deleted entries can have no individually usable anchors.
    // Bound recovery to a short interior sequence in loaded regions.
    if (!old)
      while (!b && next < link.last && next - i < 8 &&
             regions.contains(leg[next].tile) &&
             !has_motor_path(regions, leg[next]))
        b = motor_path(regions, leg[++next]);
    if (!b)
      continue;
    const auto from = endpoint(*a, regions.at(before.tile).origin, false);
    // A stray entry from a distant tile can precede another obsolete
    // lane. Include that next lane only when neither end of the stray
    // is near the route and the immediate anchors do not join.
    const auto *recorded = referenced_path(regions, original);
    if (recorded && next == i + 1 && next < link.last) {
      const auto origin = regions.at(original.tile).origin;
      const auto following =
          endpoint(*b, regions.at(leg[next].tile).origin, true);
      if (horizontal(from.position,
                     endpoint(*recorded, origin, true).position) > 100 &&
          horizontal(endpoint(*recorded, origin, false).position,
                     following.position) > 100 &&
          !from.connects(following)) {
        if (const auto *anchor = motor_path(regions, leg[next + 1])) {
          ++next;
          b = anchor;
        }
      }
    }
    const auto after = leg[next];
    const auto to = endpoint(*b, regions.at(after.tile).origin, true);
    if (old) {
      const auto origin = regions.at(original.tile).origin;
      if (horizontal(from.position, endpoint(*old, origin, true).position) <=
              3 &&
          horizontal(endpoint(*old, origin, false).position, to.position) <= 3)
        continue;
      // Adjacent lanes on the same owner may describe a lane change,
      // which is handled when the guide samples its blended path.
      const auto parallel = [&](const LegPath &ref, const world::Path &path) {
        return ref.tile == original.tile && ref.object == original.object &&
               horizontal(path.points.front(), old->points.front()) <= 6 &&
               horizontal(path.points.back(), old->points.back()) <= 6;
      };
      if (parallel(before, *a) || parallel(after, *b))
        continue;
    }
    float declared = 0;
    std::set tiles{before.tile, after.tile};
    for (auto j = i; j < next; ++j) {
      declared += std::max(0.f, leg[j].length);
      tiles.insert(leg[j].tile);
    }
    const float budget = std::clamp(declared * 1.4f + 6.f, 12.f, 100.f);
    if (horizontal(from.position, to.position) > budget || tiles.size() > 3)
      continue;
    std::vector<Passage> candidates;
    for (const auto tile : tiles) {
      const auto &region = regions.at(tile);
      for (const auto &path : region.tile.paths) {
        if (&path == a || &path == b || path.kind != 0 || path.direction == 2 ||
            path.points.size() < 2)
          continue;
        const auto start = endpoint(path, region.origin, true);
        const auto end = endpoint(path, region.origin, false);
        if (horizontal(start.position, from.position) > budget ||
            horizontal(end.position, to.position) > budget)
          continue;
        float length = 0;
        for (std::size_t j = 1; j < path.points.size(); ++j)
          length += horizontal(path.points[j - 1], path.points[j]);
        const LegPath ref{path.object_id, path.index, tile, length};
        if (length > .001f && length <= budget &&
            motor_path(regions, ref) == &path)
          candidates.push_back({start, end, ref, false});
      }
    }
    if (candidates.size() > 256)
      continue;
    Segments chain, replacement;
    std::vector<bool> used(candidates.size());
    bool found = false, ambiguous = false;
    std::size_t visits = 0;
    const auto search = [&](auto &&self, const End &here,
                            float remaining) -> void {
      if (++visits > 1024 || chain.size() > 16) {
        ambiguous = true;
        return;
      }
      if (here.connects(to)) {
        if (found)
          ambiguous = true;
        else {
          found = true;
          replacement = chain;
        }
        return;
      }
      for (std::size_t j = 0; j < candidates.size() && !ambiguous; ++j) {
        const auto &candidate = candidates[j];
        if (used[j] || candidate.ref.length > remaining ||
            !here.connects(candidate.start))
          continue;
        used[j] = true;
        chain.push_back(candidate.ref);
        self(self, candidate.end, remaining - candidate.ref.length);
        chain.pop_back();
        used[j] = false;
      }
    };
    search(search, from, budget);
    if (!found || ambiguous)
      continue;
    const auto removed = next - i;
    leg.erase(leg.begin() + static_cast<std::ptrdiff_t>(i),
              leg.begin() + static_cast<std::ptrdiff_t>(next));
    leg.insert(leg.begin() + static_cast<std::ptrdiff_t>(i),
               replacement.begin(), replacement.end());
    link.last = link.last - removed + replacement.size();
    // The replacement is already connected end to end, including both anchors.
    i = i - 1 + replacement.size();
  }
}

// When a deleted lane carried a formal shared station, recover the
// connecting paths first, then let the actual platform constrain the new
// station parameter. Never move the marker or bypass a passenger call.
void restore_missing_berth(const std::map<std::size_t, Region> &regions,
                           const Stand &stand, StationLink &arrival,
                           Segments &a, StationLink &departure, Segments &b) {
  if (!stand.located || a.size() < 2 || b.size() < 2 ||
      arrival.last != a.size() - 1 || arrival.first >= arrival.last ||
      departure.first != 0 || !departure.last || departure.last >= b.size() ||
      !same_lane(a.back(), b.front()) || !regions.contains(a.back().tile) ||
      has_motor_path(regions, a.back()))
    return;
  if (!motor_path(regions, a[a.size() - 2]))
    return;
  std::size_t next = 1;
  while (next < departure.last && next < 8 && regions.contains(b[next].tile) &&
         !has_motor_path(regions, b[next]))
    ++next;
  if (!motor_path(regions, b[next]))
    return;
  Segments chain{a[a.size() - 2], a.back()};
  chain.insert(chain.end(), b.begin() + 1,
               b.begin() + static_cast<std::ptrdiff_t>(next + 1));
  StationLink probe{};
  probe.last = chain.size() - 1;
  repair_track_entry(regions, probe, chain);
  if (std::ranges::any_of(
          chain, [&](const auto &ref) { return !motor_path(regions, ref); }))
    return;
  const float heading = stand.stop.heading * std::numbers::pi_v<float> / 180.f;
  const Point3 forward{std::sin(heading), 0, std::cos(heading)};
  std::optional<std::size_t> marker;
  float along = 0, best = 6;
  bool ambiguous = false;
  for (std::size_t i = 0; i < chain.size(); ++i) {
    const auto &ref = chain[i];
    const auto &path = *motor_path(regions, ref);
    const auto origin = regions.at(ref.tile).origin;
    float length = 0, distance = 0, nearest = 6;
    for (std::size_t j = 1; j < path.points.size(); ++j) {
      const auto p = origin + travel(path, j - 1), q = origin + travel(path, j);
      const auto run = q - p;
      const float horizontal_length = horizontal(p, q);
      if (horizontal_length <= .001f)
        continue;
      const float t =
          std::clamp(dot(stand.position - p, run) / dot(run, run), 0.f, 1.f);
      const auto point = p + run * t, offset = stand.position - point;
      const float gap = horizontal(point, stand.position);
      if (gap < nearest && std::abs(offset.y) <= 1.5f &&
          std::abs(dot(offset, forward)) <= 2 &&
          dot(normalized(run), forward) >= .85f) {
        nearest = gap;
        distance = length + horizontal_length * t;
      }
      length += horizontal_length;
    }
    if (nearest >= 6 || length <= .001f)
      continue;
    if (marker && std::abs(best - nearest) < .3f)
      ambiguous = true;
    if (nearest < best - .3f || !marker) {
      marker = i;
      best = nearest;
      along = ref.length > 0 ? distance * ref.length / length : distance;
      ambiguous = false;
    }
  }
  if (!marker || ambiguous)
    return;
  a.resize(a.size() - 2);
  a.insert(a.end(), chain.begin(),
           chain.begin() + static_cast<std::ptrdiff_t>(*marker + 1));
  arrival.last = a.size() - 1;
  arrival.along_end = along;
  Segments outgoing(chain.begin() + static_cast<std::ptrdiff_t>(*marker),
                    chain.end());
  const auto added = outgoing.size();
  outgoing.insert(outgoing.end(),
                  b.begin() + static_cast<std::ptrdiff_t>(next + 1), b.end());
  b = std::move(outgoing);
  departure.last = departure.last - next + added - 1;
  departure.along_start = along;
}

world::RoadReading road_ahead(const Route &route, Point3 nose, Point3 forward) {
  const auto leg = std::max<std::size_t>(1, route.index);
  if (leg >= route.guides.size() || route.complete)
    return {};
  const auto &g = route.guides[leg];
  float best = 10, station = 0, offset = 0;
  for (std::size_t j = 1; j < g.points.size(); ++j) {
    const auto a = g.points[j - 1], v = g.points[j] - a;
    const float run = g.distances[j] - g.distances[j - 1];
    if (run < .001f)
      continue;
    const float alignment = dot(v, forward) / run;
    if (alignment < .6f)
      continue;
    const float t = std::clamp(
        ((nose.x - a.x) * v.x + (nose.z - a.z) * v.z) / (run * run), 0.f, 1.f);
    const auto d = nose - (a + v * t);
    const auto gap = std::hypot(d.x, d.z);
    if (gap > 2.8f || std::abs(d.y) > 2)
      continue;
    const float cost = dot(d, d) + 3 * (1 - alignment);
    if (cost >= best)
      continue;
    best = cost;
    offset = gap;
    station = g.distances[j - 1] + t * run;
  }
  if (best >= 10)
    return {};
  world::RoadReading result;
  result.offset = offset;
  const LaneSpan *preceding = nullptr;
  for (const auto &lane : g.lanes) {
    if (lane.begin > station + 100)
      break;
    if (lane.begin <= station && lane.end >= station)
      result.speed_limit = lane.speed_limit;
    if (lane.begin > station && lane.signal >= 0 &&
        (!preceding || preceding->object != lane.object ||
         preceding->signal != lane.signal)) {
      result.signal_index = lane.signal;
      result.signal_object = lane.object;
      result.signal_distance = lane.begin - station;
      result.stop_line = g.sample(lane.begin);
      result.direction =
          normalized(g.sample(lane.begin + 1) - g.sample(lane.begin - 1));
      break;
    }
    preceding = &lane;
  }
  return result;
}

bool faces_platform(const Route &route, std::size_t index, float heading) {
  const auto leg = std::max<std::size_t>(index, 1);
  if (leg >= route.guides.size())
    return true;
  const auto &guide = route.guides[leg];
  const auto target = index ? guide.end : guide.start;
  if (!target)
    return true;
  const auto travel = guide.sample(*target + 1) - guide.sample(*target - 1);
  return travel.x * std::sin(heading) + travel.z * std::cos(heading) >= 0;
}

// Parallel slots on one spline share the same longitudinal sample grid.
// StnLinks lists them in lateral order, including the final lane at a stop
// with a zero entry length. They describe one traversal of the spline.
struct LaneChange {
  const world::Path &from;
  const world::Path &to;
  float start{}, end{1};
  Point3 sample(std::size_t j, bool reverse) const {
    const auto last = from.points.size() - 1;
    const auto index = reverse ? last - j : j;
    if (&from == &to)
      return from.points[index];
    const float u =
        std::clamp((float(j) / float(last) - start) / (end - start), 0.f, 1.f);
    const float weight = u * u * (3 - 2 * u);
    return from.points[index] +
           (to.points[index] - from.points[index]) * weight;
  }
};

passengers::Call demand_call(const world::Stop &stop, float time, bool final) {
  return {stop.id, stop.boarding_min, stop.boarding_max, stop.alighting, time,
          final};
}
} // namespace

std::map<std::uint32_t, std::size_t>
station_tiles(const TimetableData &timetable) {
  std::map<std::uint32_t, std::size_t> result;
  for (const auto &file : timetable.stop_lists) {
    data::Reader reader(file);
    std::string tag;
    while (reader.tag(tag)) {
      if (tag != "[busstop]")
        continue;
      reader.text();
      auto tile = reader.integer();
      result.try_emplace(reader.integer(), tile);
    }
  }
  return result;
}

Point3 Guide::sample(float distance) const {
  if (points.empty())
    return {};
  if (!(distance > 0) || points.size() == 1)
    return points.front();
  if (distance >= distances.back())
    return points.back();
  const auto next =
      std::upper_bound(distances.begin(), distances.end(), distance);
  const auto i = static_cast<std::size_t>(next - distances.begin());
  const float t =
      (distance - distances[i - 1]) / (distances[i] - distances[i - 1]);
  return points[i - 1] + (points[i] - points[i - 1]) * t;
}

// A moved bus stop can leave its previous offset in StnLinks. Prefer the
// marker only if it can be projected close to the *same* declared lane.
float Guide::station(Point3 marker, float nominal, float begin) const {
  if (points.size() < 2 || horizontal(sample(nominal), marker) <= 8)
    return nominal;
  float nearest = 8, result = nominal;
  begin = std::max(0.f, begin);
  auto first = std::upper_bound(distances.begin(), distances.end(), begin);
  for (auto i = std::size_t(first - distances.begin()); i < points.size();
       ++i) {
    const auto a = points[i - 1], v = points[i] - a, d = marker - a;
    const float squared = v.x * v.x + v.z * v.z;
    if (squared < .000001f)
      continue;
    const float u = std::clamp((d.x * v.x + d.z * v.z) / squared, 0.f, 1.f);
    const auto p = a + v * u;
    const float gap = horizontal(p, marker);
    if (gap < nearest && std::abs(p.y - marker.y) < 3) {
      nearest = gap;
      result = std::lerp(distances[i - 1], distances[i], u);
    }
  }
  return result;
}

std::shared_ptr<const Schedule> Route::join(const Content &content,
                                            const fs::path &file,
                                            ScheduleSelection selection,
                                            unsigned count,
                                            TimetableData::Date date) {
  if (count == 1) {
    services.clear();
    service = 0;
    layover = 0;
    return {};
  }
  if (!count || key(file.extension().string()) != ".ttl")
    throw std::invalid_argument(
        "a tour requires consecutive trips from a .ttl line");
  if (!date.ok())
    throw std::invalid_argument("invalid tour date");
  const bool project =
      selection.timetable && !selection.timetable->project_id.empty();
  const auto line =
      project ? selection.timetable->file(platform::utf8(file.filename()))
              : content.require(file);
  if (project && line != fs::canonical(file))
    throw std::invalid_argument("inactive timetable line");
  auto folder = line.parent_path().parent_path();
  if (project)
    folder = content.require(selection.timetable->map_folder);
  else if (key(folder.parent_path().filename().string()) == "chrono")
    folder = folder.parent_path().parent_path();
  else if (!selection.timetable &&
           key(line.parent_path().filename().string()) == "ttdata")
    selection.timetable = std::make_shared<TimetableData>(
        TimetableData::load(folder, selection.service_date));
  const auto start = selection.start_seconds;
  selection.start_seconds.reset();
  auto joined = std::make_shared<Schedule>();
  std::vector<TourLeg> plan;
  struct SharedBerth {
    std::uint32_t from, to;
    std::size_t from_tile, to_tile;
  };
  std::vector<SharedBerth> shared_berths;
  float shift = 0, rollover = 0;
  for (unsigned i = 0; i < count; ++i) {
    auto part = Schedule::load(line, selection);
    if (part.stops.size() < 2)
      throw std::runtime_error("tour trip needs at least two stops");
    if (!i) {
      joined->timetable = selection.timetable = part.timetable;
      joined->line = part.line;
      joined->target = part.target;
      joined->profile = part.profile;
      if (start)
        shift = *start - part.stops.front().departure;
    }
    const float nominal = part.stops.front().departure + shift;
    if (!std::isfinite(nominal) || std::abs(nominal) > 1.e8f)
      throw std::runtime_error("invalid tour start");
    // Some files continue with hours 24 and above. Others return
    // to zero at midnight. Unwrap only a genuine overnight reversal.
    if (part.stops.front().departure >= 86400)
      rollover = 0;
    if (i && nominal + rollover < plan.back().departure - 43200)
      rollover += 86400;
    bool shared =
        i && part.stops.front().object_id &&
        part.stops.front().object_id == joined->stops.back().object_id;
    // Some legacy timetables duplicate a terminal marker for different
    // services on the same directed lane. A departure marker a few metres
    // behind the arrival marker is an overlapping berth, not a reverse move.
    if (i && !shared && !joined->tracks.empty() && !part.tracks.empty()) {
      auto &incoming = joined->tracks.back();
      const auto &outgoing = part.tracks.front();
      if (incoming.first_stop + incoming.stations.size() ==
              joined->stops.size() &&
          !incoming.stations.empty() && !outgoing.stations.empty()) {
        auto &a = incoming.stations.back();
        const auto &b = outgoing.stations.front();
        if (a.entry < incoming.paths.size() &&
            b.entry < outgoing.paths.size()) {
          const auto &x = incoming.paths[a.entry];
          const auto &y = outgoing.paths[b.entry];
          if (x.object == y.object && x.slot == y.slot && x.tile == y.tile &&
              b.along <= a.along && a.along - b.along <= 3.5f &&
              std::abs(a.lateral - b.lateral) <= 1.f) {
            auto &terminal = joined->stops.back();
            shared_berths.push_back({terminal.object_id,
                                     part.stops.front().object_id, a.tile,
                                     b.tile});
            // Use the upcoming service's physical passenger stand at the
            // shared call and align the incoming guide to the same offset.
            terminal.distance += b.along - a.along;
            terminal.object_id = part.stops.front().object_id;
            terminal.name = part.stops.front().name;
            a.along = b.along;
            a.lateral = b.lateral;
            a.tile = b.tile;
            shared = true;
          }
        }
      }
    }
    const auto first = joined->stops.size() - (shared ? 1 : 0);
    const float offset =
        (i ? joined->stops.back().distance : 0) - part.stops.front().distance;
    for (auto &stop : part.stops) {
      stop.distance += offset;
      stop.arrival += shift + rollover;
      stop.departure += shift + rollover;
    }
    auto &entry = part.stops.front();
    if (i) {
      auto &terminal = joined->stops.back();
      if (entry.departure < terminal.arrival - .05f)
        throw std::runtime_error("tour timetable overlaps before trip " +
                                 std::to_string(selection.trip));
      if (shared)
        terminal.departure = std::max(terminal.arrival, entry.departure);
      // Keep the passenger call when a through waypoint on a
      // deadhead and a public platform share the same stop ID.
      if (shared && terminal.stopping == 2)
        terminal.stopping = entry.stopping;
    }
    plan.push_back({selection.trip, first, first + part.stops.size() - 1,
                    entry.departure, part.stops.back().arrival, part.line,
                    part.target, part.profile, entry.stopping == 2});
    for (auto &track : part.tracks) {
      track.first_stop += first;
      joined->tracks.push_back(std::move(track));
    }
    joined->stops.insert(joined->stops.end(),
                         part.stops.begin() + (shared ? 1 : 0),
                         part.stops.end());
    ++selection.trip;
  }
  // Validate each transfer against the two motor links before the
  // journey starts. Only load paths and stop markers around boundaries.
  const auto map = TerrainMap::load(folder);
  world::Loader loader(content, folder, map, selection.service_date);
  const auto origins = tile_origins(map, 0);
  std::map<std::size_t, Region> regions;
  Route probe;
  probe.prepare(*joined, line);
  auto stops = joined->timetable ? station_tiles(*joined->timetable)
                                 : std::map<std::uint32_t, std::size_t>{};
  for (const auto &track : joined->tracks)
    for (std::size_t i = 0; i < track.stations.size(); ++i)
      stops[joined->stops[track.first_stop + i].object_id] =
          track.stations[i].tile;
  auto load = [&](std::size_t index) {
    if (regions.contains(index) || index >= map.tiles.size() ||
        map.tiles[index].terrain.empty())
      return;
    auto tile = loader.load(index);
    auto &region = regions[index];
    region.origin = origins[index];
    region.tile.paths = std::move(tile.paths);
    region.tile.stops = std::move(tile.stops);
  };
  for (std::size_t i = 1; i < plan.size(); ++i) {
    const auto k = plan[i].first;
    const auto first = plan[i - 1].last;
    for (auto m = first - 1; m <= k + 1; ++m)
      if (auto found = stops.find(joined->stops[m].object_id);
          found != stops.end())
        load(found->second);
    for (auto leg = first; leg <= k + 1; ++leg)
      for (const auto &ref : probe.legs[leg])
        load(ref.tile);
  }
  for (const auto &berth : shared_berths) {
    load(berth.from_tile);
    load(berth.to_tile);
    const auto locate = [&](std::size_t tile,
                            std::uint32_t id) -> std::optional<Point3> {
      const auto region = regions.find(tile);
      if (region != regions.end())
        for (const auto &stop : region->second.tile.stops)
          if (stop.id == id)
            return region->second.origin + stop.position;
      return {};
    };
    const auto from = locate(berth.from_tile, berth.from);
    const auto to = locate(berth.to_tile, berth.to);
    if (!from || !to || horizontal(*from, *to) > 5 ||
        std::abs(from->y - to->y) > 1)
      throw std::runtime_error("disconnected overlapping terminal stands");
  }
  probe.bind(regions, *joined);
  for (std::size_t i = 1; i < plan.size(); ++i) {
    const auto k = plan[i].first;
    const auto &a = probe.guides[k];
    if (k != plan[i - 1].last && probe.legs[k].empty())
      throw std::runtime_error(
          "Missing authored terminal transfer before trip " +
          std::to_string(plan[i].trip));
    const auto fail = [&] {
      throw std::runtime_error("disconnected tour geometry before trip " +
                               std::to_string(plan[i].trip));
    };
    const auto validate = [&](std::size_t boundary) {
      const auto &incoming = probe.guides[boundary];
      const auto &outgoing = probe.guides[boundary + 1];
      if (!probe.stands[boundary].located || !incoming.end || !outgoing.start ||
          !incoming.start || !outgoing.end ||
          incoming.references != probe.legs[boundary].size() ||
          outgoing.references != probe.legs[boundary + 1].size() ||
          *incoming.end <= *incoming.start || *outgoing.end <= *outgoing.start)
        fail();
      const auto from = incoming.sample(*incoming.end);
      const auto to = outgoing.sample(*outgoing.start);
      const auto in = normalized(from - incoming.sample(*incoming.end - 2));
      const auto out = normalized(outgoing.sample(*outgoing.start + 2) - to);
      if (horizontal(from, to) > 7 || std::abs(from.y - to.y) > 2 ||
          dot(in, out) < .6f || std::abs(dot(to - from, out)) > 2)
        fail();
    };
    validate(k);
    if (k != plan[i - 1].last)
      validate(plan[i - 1].last);
    if (k != plan[i - 1].last) {
      // Distinct stands retain their own stop rows, including the
      // distance travelled between them before the next service starts.
      const auto distance = *a.end - *a.start;
      for (auto it = joined->stops.begin() + static_cast<std::ptrdiff_t>(k);
           it != joined->stops.end(); ++it)
        it->distance += distance;
    }
  }
  using namespace std::chrono;
  service_day =
      sys_days(date) - days{int(std::floor(plan.front().departure / 86400.f))};
  services = std::move(plan);
  service = 0;
  layover = 0;
  return joined;
}

void Route::prepare(const Schedule &schedule, const fs::path &file,
                    unsigned *skipped_links) {
  stands.assign(schedule.stops.size(), {});
  pass.resize(schedule.stops.size());
  last_call = 0;
  for (std::size_t i = 0; i < pass.size(); ++i) {
    pass[i] = schedule.stops[i].stopping == 2;
    if (!pass[i])
      last_call = i;
  }
  legs = entries(schedule, file, links, skipped_links);
  ++line_revision;
  lines.assign(legs.size(), {});
  guides.assign(legs.size(), {});
}

void Route::load_stands(Landscape &l, const Schedule &schedule,
                        const fs::path &file) {
  prepare(schedule, file);
  // Station markers can live in a different tile from every path reference.
  // Resolve their authored owners once, then retain those regions as we stream.
  try {
    std::map<std::uint32_t, std::size_t> owners;
    if (schedule.timetable)
      owners = station_tiles(*schedule.timetable);
    else if (key(file.parent_path().filename().string()) == "ttdata")
      owners =
          station_tiles(TimetableData::load(file.parent_path().parent_path()));
    for (const auto &stop : schedule.stops)
      if (const auto it = owners.find(stop.object_id); it != owners.end())
        stop_regions.insert(it->second);
  } catch (const std::exception &error) {
    l.warn(std::string("Station tile lookup: ") + error.what());
  }
  refresh(l, schedule);
}

void Route::start(Landscape &l, vehicle::Bus &bus, const fs::path &file) {
  auto plan = std::move(services);
  auto map_density = std::move(density);
  const auto factor = passenger_factor;
  auto day = service_day;
  const auto previous_service = service;
  const auto reset_revision = line_revision + 1;
  *this = {};
  line_revision = reset_revision;
  services = std::move(plan);
  service_day =
      l.options.duty ? std::chrono::sys_days(l.options.duty->service_day) : day;
  service = previous_service;
  seed = l.options.seed;
  passenger_factor = factor;
  density = std::move(map_density);
  demand_time = bus.state().time;
  bus.set_passengers(0);
  if (!bus.host().schedule)
    return;
  const auto &schedule = *bus.host().schedule;
  load_stands(l, schedule, file);
  if (!stands.empty()) {
    std::size_t nearest = 0;
    float best = 90;
    // A joined tour can return to this location several times. An
    // adjacent stand on a later trip is not a candidate for the start.
    const auto last =
        services.empty() ? stands.size() - 1 : services.front().last;
    for (std::size_t i = 0; i < last; ++i)
      if (stands[i].located) {
        float d = horizontal(stands[i].position, bus.state().position);
        if (d < best && faces_platform(*this, i, bus.state().heading)) {
          nearest = i;
          best = d;
        }
      }
    seek(bus, nearest);
  }
}

void Route::seek(vehicle::Bus &bus, std::size_t stop) {
  if (stop >= stands.size())
    throw std::out_of_range("stop outside the selected service");
  bus.set_stop(stop);
  change(stop);
  // Keep an explicit initial sign or imported matrix until the actual
  // service changes. Resetting from a later trip restores the first.
  select_service(bus, false);
}

void Route::refresh(Landscape &l, const vehicle::Bus &bus) {
  revision = l.revision;
  if (!bus.host().schedule)
    return;
  refresh(l, *bus.host().schedule);
}

void Route::refresh(Landscape &l, const Schedule &schedule) {
  revision = l.revision;
  // A long link can leave and re-enter the visible tile set. Binding only
  // streamed scenery then selects the first unrelated contiguous fragment.
  // Keep the authored path and platform data independently of draw range.
  if (l.options.project)
    route_regions.clear();
  auto required = stop_regions;
  for (const auto &leg : legs)
    for (const auto &ref : leg)
      required.insert(ref.tile);
  for (const auto &track : schedule.tracks)
    for (const auto &station : track.stations)
      required.insert(station.tile);
  std::erase_if(route_regions, [&](const auto &entry) {
    return !required.contains(entry.first) && !l.loaded.contains(entry.first);
  });
  const auto remember = [&](std::size_t index, const world::Tile &tile) {
    auto &r = route_regions[index];
    r.origin = l.origins[index];
    r.tile.paths = tile.paths;
    r.tile.stops = tile.stops;
    r.tile.waiting_areas = tile.waiting_areas;
  };
  for (const auto &[index, region] : l.loaded)
    if (!route_regions.contains(index))
      remember(index, region.tile);
  const auto load = [&](std::size_t index) {
    if (route_regions.contains(index) || index >= l.map.tiles.size() ||
        !l.map.tiles[index].available())
      return;
    try {
      auto tile = l.loader.load(index);
      if (l.options.project)
        l.options.project->apply(tile, l.map);
      remember(index, tile);
    } catch (const std::runtime_error &error) {
      l.warn(error.what());
    }
  };
  for (auto index : required)
    load(index);
  bind(route_regions, schedule, &l.map);
}

void Route::bind(const std::map<std::size_t, Region> &regions,
                 const Schedule &schedule, const TerrainMap *map) {
  if (schedule.stops.size() != stands.size())
    throw std::invalid_argument("wrong schedule for route");
  std::map<std::uint32_t, std::vector<std::size_t>> stops;
  std::map<std::string, std::vector<std::size_t>> named;
  for (std::size_t i = 0; i < stands.size(); ++i) {
    const auto &s = schedule.stops[i];
    if (s.object_id)
      stops[s.object_id].push_back(i);
    else
      named[key(to_utf8(s.name))].push_back(i);
  }
  // Rebuild on streaming changes only. The guide-only probes for AI
  // and timetable transfers never create an outside player crowd.
  std::vector<world::WaitingRegion> areas;
  if (map)
    for (const auto &[tile, r] : regions)
      areas.push_back({tile, r.origin, r.tile.waiting_areas});
  for (auto &[tile, r] : regions)
    for (const auto &s : r.tile.stops) {
      const auto assign = [&](std::size_t id) {
        stands[id] = Stand{s, r.origin + s.position, true, {}};
        if (map)
          stands[id].waiting = world::waiting_layout(*map, tile, s, areas);
      };
      if (auto it = stops.find(s.id); it != stops.end())
        for (auto id : it->second)
          assign(id);
      if (auto it = named.find(key(s.name)); it != named.end())
        for (auto id : it->second)
          if (!stands[id].located)
            assign(id);
    }
  for (std::size_t i = 1; i + 1 < legs.size(); ++i)
    restore_crossing(regions, stands[i], links[i], legs[i], links[i + 1],
                     legs[i + 1]);
  std::vector<bool> legacy(legs.size());
  for (const auto &track : schedule.tracks)
    for (std::size_t j = 1; j < track.stations.size(); ++j)
      if (track.first_stop + j < legacy.size())
        legacy[track.first_stop + j] = true;
  for (std::size_t i = 1; i + 1 < legs.size(); ++i)
    if (legacy[i] && legacy[i + 1])
      restore_missing_berth(regions, stands[i], links[i], legs[i], links[i + 1],
                            legs[i + 1]);
  for (std::size_t i = 1; i < legs.size(); ++i)
    if (legacy[i])
      repair_track_entry(regions, links[i], legs[i]);
  paths_found = 0;
  ++line_revision;
  for (std::size_t i = 0; i < legs.size(); ++i) {
    auto &line = lines[i];
    line.clear();
    auto &guide = guides[i];
    guide = {};
    if (legs[i].empty()) {
      if (i)
        guide.failure = "no authored path references";
      continue;
    }
    const auto &link = links[i];
    std::optional<Point3> previous;
    if (i && stands[i - 1].located)
      previous = stands[i - 1].position;
    bool interrupted = false;
    for (std::size_t segment = 0; segment < legs[i].size(); ++segment) {
      const auto &ref = legs[i][segment];
      const auto describe = [&] {
        return "tile " + std::to_string(ref.tile) + " object " +
               std::to_string(ref.object) + " path " + std::to_string(ref.slot);
      };
      auto ti = regions.find(ref.tile);
      if (ti == regions.end()) {
        if (guide.failure.empty())
          guide.failure = "missing " + describe();
        interrupted = !guide.points.empty();
        continue;
      }
      auto &r = ti->second;
      auto &paths = r.tile.paths;
      const auto find = [&](int slot) {
        return std::find_if(paths.begin(), paths.end(), [&](const auto &item) {
          return item.object_id == ref.object && item.index == slot;
        });
      };
      auto part = find(ref.slot);
      if (part == paths.end() || part->points.size() < 2) {
        if (guide.failure.empty())
          guide.failure = "missing or empty " + describe();
        interrupted = !guide.points.empty();
        continue;
      }
      ++paths_found;
      if (interrupted)
        continue;
      const auto first = segment;
      auto exit = part;
      while (segment + 1 < legs[i].size()) {
        const auto &next = legs[i][segment + 1];
        if (next.tile != ref.tile || next.object != ref.object)
          break;
        if (next.slot == exit->index) {
          // A repeated open lane is one physical traversal. A closed
          // path could genuinely be traversed again.
          if (!legacy[i] ||
              horizontal(exit->points.front(), exit->points.back()) <= .65f)
            break;
        } else {
          auto lane = find(next.slot);
          if (lane == paths.end() || lane->spline != part->spline ||
              lane->kind != part->kind || lane->direction != part->direction ||
              lane->points.size() != part->points.size() ||
              horizontal(lane->points.front(), exit->points.front()) > 6 ||
              horizontal(lane->points.back(), exit->points.back()) > 6)
            break;
          // An object can author lane changes just like a spline. Do
          // not merge distinct connected junction arcs or crossing lanes.
          if (!part->spline &&
              (!legacy[i] || lane->kind != 0 || lane->direction == 2 ||
               horizontal(travel(*exit, exit->points.size() - 1),
                          travel(*lane, 0)) <= 3 ||
               dot(endpoint(*exit, {}, true).heading,
                   endpoint(*lane, {}, true).heading) < .85f ||
               dot(endpoint(*exit, {}, false).heading,
                   endpoint(*lane, {}, false).heading) < .85f))
            break;
          exit = lane;
        }
        ++segment;
        ++paths_found;
      }
      const bool start_here = first <= link.first && link.first <= segment;
      const bool end_here = first <= link.last && link.last <= segment;
      LaneChange lanes{*part, *exit};
      if (ref.length > 0) {
        if (start_here)
          lanes.start = std::clamp(link.along_start / ref.length, 0.f, .85f);
        if (end_here) {
          lanes.end = std::clamp(link.along_end / ref.length, .001f, 1.f);
          // The authored destination lane must already be reached at
          // the stop, even when both stations share a short section.
          lanes.start = std::min(lanes.start, std::max(0.f, lanes.end - .1f));
        }
      }
      auto &points = part->points;
      bool reverse = part->direction == 1;
      if (previous && part->direction == 2)
        reverse = horizontal(r.origin + points.back(), *previous) <
                  horizontal(r.origin + points.front(), *previous);
      float begin = guide.distances.empty() ? 0 : guide.distances.back();
      std::vector<float> lane_stations;
      if (part != exit)
        lane_stations.reserve(points.size());
      for (std::size_t j = 0; j < points.size(); ++j) {
        const auto p = r.origin + lanes.sample(j, reverse);
        if (!guide.points.empty()) {
          const float delta = horizontal(p, guide.points.back());
          if (j == 0) {
            guide.largest_gap = std::max(guide.largest_gap, delta);
            if (delta > 3) {
              if (guide.failure.empty())
                guide.failure =
                    "gap " + std::to_string(delta) + " m before " + describe();
              interrupted = true;
              break;
            }
          }
          if (delta < .001f) {
            if (part != exit)
              lane_stations.push_back(guide.distances.back());
            continue;
          }
          guide.distances.push_back(guide.distances.back() + delta);
        } else
          guide.distances.push_back(0);
        guide.points.push_back(p);
        if (part != exit)
          lane_stations.push_back(guide.distances.back());
        previous = p;
      }
      if (interrupted || guide.distances.back() <= begin)
        continue;
      const float end = guide.distances.back();
      auto station = [&](const Stand &stand, float d) {
        const float scale = ref.length > 0 ? (end - begin) / ref.length : 1.f;
        float nominal = std::clamp(begin + d * scale, begin, end);
        if (lane_stations.size() >= 2 && ref.length > 0) {
          // A lane change adds arc length. Map the authored offset to
          // the same sampled spline parameter used for the lane blend.
          const auto last = lane_stations.size() - 1;
          const float parameter =
              std::clamp(d / ref.length, 0.f, 1.f) * static_cast<float>(last);
          const auto j =
              std::min(static_cast<std::size_t>(parameter), last - 1);
          nominal = std::lerp(lane_stations[j], lane_stations[j + 1],
                              parameter - static_cast<float>(j));
        }
        return stand.located ? guide.station(stand.position, nominal, begin)
                             : nominal;
      };
      if (start_here && i)
        guide.start = station(stands[i - 1], link.along_start);
      if (end_here)
        guide.end = station(stands[i], link.along_end);
      float limit = 50.f / 3.6f;
      for (const auto &rule : part->rules)
        if (rule.type == "speedlimit" && !rule.group && rule.value > 0)
          limit = rule.value / 3.6f;
      guide.lanes.push_back({begin, end, limit, part->object_id, part->signal});
      guide.references += segment - first + 1;
    }
    if (guide.failure.empty() &&
        (!guide.start || !guide.end || *guide.end <= *guide.start))
      guide.failure =
          "invalid station offsets " + std::to_string(link.along_start) +
          " to " + std::to_string(link.along_end) + " at references " +
          std::to_string(link.first) + " to " + std::to_string(link.last);
    if (guide.points.size() < 2)
      continue;
    const float start = guide.start.value_or(0),
                end = guide.end.value_or(guide.distances.back());
    if (end <= start)
      continue;
    line.push_back(guide.sample(start));
    for (std::size_t j = 0; j < guide.points.size(); ++j)
      if (guide.distances[j] > start + .001f &&
          guide.distances[j] < end - .001f)
        line.push_back(guide.points[j]);
    line.push_back(guide.sample(end));
  }
}

const Stand *Route::current() const {
  return index < stands.size() && stands[index].located ? &stands[index]
                                                        : nullptr;
}

bool Route::final_call() const {
  if (index == last_call)
    return true;
  // On approach the next leg has not necessarily been selected yet.
  // An empty departure from a shared platform still unloads the bus.
  for (std::size_t i = 1; i < services.size(); ++i) {
    if (services[i - 1].last == index && services[i].first != index)
      return true;
    if (services[i].first == index)
      return services[i].starts_without_boarding;
  }
  return false;
}

unsigned Route::waiting() const {
  if (arrived)
    return boarding;
  const auto *stand = current();
  if (!stand || complete || waypoint(index) || final_call())
    return 0;
  return passengers::exchange(demand_call(stand->stop, demand_time, false),
                              seed, onboard, capacity, passenger_factor,
                              density)
      .board;
}

float Route::stand_heading() const {
  const auto leg = std::max<std::size_t>(1, index);
  if (leg < guides.size()) {
    const auto &guide = guides[leg];
    if (const auto target = index ? guide.end : guide.start) {
      const auto tangent =
          guide.sample(*target + 1) - guide.sample(*target - 1);
      if (std::hypot(tangent.x, tangent.z) > .001f)
        return std::atan2(tangent.x, tangent.z);
    }
  }
  const auto *stand = current();
  return stand ? stand->stop.heading * std::numbers::pi_v<float> / 180.f : 0.f;
}

bool Route::waypoint_halt(std::size_t i) const {
  if (!waypoint(i))
    return false;
  if (i + 1 == stands.size())
    return true;
  return i && std::any_of(services.begin(), services.end(),
                          [i](const auto &leg) { return leg.first == i; });
}

void Route::change(std::size_t value) {
  index = value;
  boarding = leaving = 0;
  service_clock = dwell = layover = 0;
  distance = 0;
  at_stop = arrived = served = complete = request = encountered =
      stopped_at_call = false;
}

void Route::select_service(vehicle::Bus &bus, bool at_boundary) {
  if (services.empty())
    return;
  std::size_t selected = 0;
  while (selected + 1 < services.size()) {
    auto first = services[selected + 1].first;
    if (first > index || (first == index && !at_boundary))
      break;
    ++selected;
  }
  if (selected == service)
    return;
  const auto &leg = services.at(selected);
  bus.set_service(leg.line, leg.target, leg.profile, selected, leg.first);
  service = selected;
}

Route::Observation Route::prepare_step(Landscape &l, vehicle::Bus &bus) {
  if (revision != l.revision)
    refresh(l, bus);
  const auto &state = bus.state();
  demand_time = state.time;
  if (state.next_stop != index) {
    change(state.next_stop);
    select_service(bus, false);
  }
  const Point3 travel{std::sin(state.heading), 0, std::cos(state.heading)};
  const auto nose =
      state.position + travel * (.5f * bus.spec().size.z + bus.spec().centre.z);
  return {nose, travel, state.speed, road_ahead(*this, nose, travel)};
}
void Route::observe_road(float dt, const world::Traffic &traffic,
                         const Observation &o) {
  monitor.step(traffic, o.nose, o.forward, o.speed, dt, o.guided);
}
void Route::step(float dt, Landscape &l, vehicle::Bus &bus,
                 ticketing::Desk *desk, passengers::Cabin *cabin) {
  const auto observation = prepare_step(l, bus);
  observe_road(dt, l.traffic, observation);
  step_service(dt, l, bus, desk, cabin);
}
void Route::step_service(float dt, const Landscape &l, vehicle::Bus &bus,
                         ticketing::Desk *desk, passengers::Cabin *cabin,
                         bool manual) {
  const auto &state = bus.state();
  const auto *stand = current();
  if (!stand || complete)
    return;
  const auto &stop = stand->stop;
  distance = horizontal(stand->position, state.position);
  const float reach = std::clamp(stop.range, 7.f, 25.f);
  // A turning loop can put the next station on the opposite carriageway
  // within the radius of the platform we just left. A request there would
  // open the automatic rear doors and serve both stops at once.
  // At a terminal two consecutive, same-direction stands can have
  // overlapping service radii. Wait until the vehicle leaves the first
  // stand before requesting the second, or the automatic rear doors can
  // open at the old stand again before the driver has begun to move.
  const bool still_at_previous =
      index && distance > 10 && distance <= reach &&
      stands[index - 1].located &&
      horizontal(stands[index - 1].position, state.position) < 10;
  const bool approaching = distance < 90 && !still_at_previous &&
                           faces_platform(*this, index, state.heading);
  // A long vehicle can reach the berth with its front door while its body
  // origin remains outside a short authored stopping radius.
  const Point3 forward{std::sin(state.heading), 0, std::cos(state.heading)};
  const auto entrance =
      state.position +
      forward * (.5f * bus.spec().size.z + bus.spec().centre.z - 1.25f);
  const float berth_distance =
      std::min(distance, horizontal(stand->position, entrance));
  at_stop =
      approaching && berth_distance <= reach && std::abs(state.speed) < .30f;
  const auto departure_wait = [&] {
    if (!service || services[service].first != index)
      return 0.f;
    const auto days = (std::chrono::sys_days(state.date) - service_day).count();
    const double now = static_cast<double>(days) * 86400 + state.time;
    return std::max(0.f, float(services[service].departure - now));
  };
  if (waypoint(index)) {
    // A non-stopping time point still belongs to the ordered
    // timetable and its guide. Advance only when the vehicle's
    // front door reaches its station in the correct direction.
    if (!approaching || berth_distance > reach || guides.size() < 2)
      return;
    const auto &guide = guides.at(std::max<std::size_t>(1, index));
    const auto target = index ? guide.end : guide.start;
    if (!target)
      return;
    const auto offset = guide.sample(*target) - entrance;
    if (dot(offset, forward) > 1.1f ||
        horizontal(entrance, guide.sample(*target)) > 9)
      return;
    if (waypoint_halt(index)) {
      if (!at_stop || std::abs(state.speed) > .15f)
        return;
      select_service(bus, true);
      layover = departure_wait();
      if (layover > 0)
        return;
    }
    ++passed_count;
    ++served_count;
    if (index + 1 < stands.size()) {
      bus.command(vehicle::Action::NextStop);
      change(bus.state().next_stop);
    } else
      complete = served = true;
    return;
  }
  // A manual driver can depart a demand-free terminal without opening the
  // doors, or miss a passenger call entirely. Observe the directed berth
  // before advancing, so passing a nearby opposite carriageway cannot skip it.
  if (manual && !arrived && approaching) {
    const float heading = stand_heading();
    const Point3 direction{std::sin(heading), 0, std::cos(heading)};
    const Point3 lateral{direction.z, 0, -direction.x};
    const auto offset = entrance - stand->position;
    const float along = dot(offset, direction);
    const bool on_berth = dot(forward, direction) > .7f &&
                          std::abs(dot(offset, lateral)) <= 6.f &&
                          std::abs(offset.y) <= 3.f;
    if (on_berth && std::abs(along) <= reach && (along <= 2.f || at_stop)) {
      encountered = true;
      stopped_at_call = stopped_at_call || at_stop;
    }
    if (encountered && on_berth && along > 5.f && state.speed > .3f &&
        state.door_front < .1f && state.door_rear < .1f) {
      const auto exchange = passengers::exchange(
          demand_call(stop, demand_time, final_call()), seed, onboard, capacity,
          passenger_factor, density);
      select_service(bus, true);
      // Only credit a stationary call with no passengers to exchange.
      served = stopped_at_call && !exchange.board && !exchange.leave;
      if (served)
        ++served_count;
      if (index + 1 < stands.size()) {
        bus.command(vehicle::Action::NextStop);
        change(bus.state().next_stop);
      } else
        complete = true;
      return;
    }
  }
  if (approaching && onboard && !request && !arrived) {
    bus.command(vehicle::Action::DoorRequest);
    request = true;
  }
  if (at_stop && std::max(state.door_front, state.door_rear) > .4f) {
    if (!arrived) {
      select_service(bus, true);
      const auto exchange = passengers::exchange(
          demand_call(stop, demand_time, final_call()), seed, onboard, capacity,
          passenger_factor, density);
      leaving = exchange.leave;
      boarding = exchange.board;
      arrived = true;
    }
    dwell += dt;
    service_clock += dt;
    if (service_clock >= .72f) {
      service_clock -= .72f;
      if (leaving &&
          (cabin ? cabin->exit_available(bus)
                 : state.door_rear > .6f || state.door_front > .65f)) {
        --leaving;
        --onboard;
        ++alighted;
      }
      if (boarding && state.door_front > .65f &&
          (!cabin || cabin->prepare_boarding(bus)) &&
          (!desk || desk->admit(bus, boarded))) {
        --boarding;
        ++onboard;
        ++boarded;
      }
      bus.set_passengers(onboard);
    }
  }
  if (arrived) {
    layover = departure_wait();
    // Delays use the same day origin as the script host, including
    // service hours after midnight. An early manual departure can
    // still be recorded once the vehicle leaves the call radius.
    if (l.options.hold_for_time && at_stop && !served)
      layover = std::max(layover, -bus.host().delay_seconds);
    if (!boarding && !leaving && !served && dwell > .6f && layover == 0) {
      served = true;
      ++served_count;
    }
  }
  if (arrived && state.door_front < .1f && state.door_rear < .1f &&
      (served || !at_stop)) {
    if (index + 1 < stands.size()) {
      bus.command(vehicle::Action::NextStop);
      change(bus.state().next_stop);
    } else
      complete = served;
  }
}
} // namespace openbus::app
