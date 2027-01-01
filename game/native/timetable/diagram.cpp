#include "navigation/service_day.hpp"
#include "project.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace openbus::timetable {
namespace {
using Index = std::size_t;
using Pattern = std::pair<std::string, Index>;

std::string xml(std::string_view text) {
  std::string out;
  for (char c : text) {
    if (c == '<')
      out += "&lt;";
    else if (c == '>')
      out += "&gt;";
    else if (c == '&')
      out += "&amp;";
    else if (c == '"')
      out += "&quot;";
    else if (c == '\'')
      out += "&apos;";
    else if (static_cast<unsigned char>(c) >= 32)
      out += c;
  }
  return out;
}

std::string clock(float seconds) {
  auto n = static_cast<unsigned>(std::round(std::max(0.f, seconds)));
  std::ostringstream out;
  out << std::setfill('0') << std::setw(2) << n / 3600 << ':' << std::setw(2)
      << n / 60 % 60;
  if (n % 60)
    out << ':' << std::setw(2) << n % 60;
  return out.str();
}

struct Rows {
  std::map<Id, std::vector<Index>> ids;
  std::map<std::string, std::vector<Index>> names;
  std::vector<Diagram::Call> match(const Schedule &service,
                                   bool reverse) const {
    std::vector<Diagram::Call> calls;
    for (Index i = 0; i < service.stops.size(); ++i) {
      const auto &station = service.stops[i];
      const auto exact = ids.find(station.object_id);
      const auto label = names.find(key(to_utf8(station.name)));
      // Never infer a particular occurrence of an ambiguous name.
      // Repeated object IDs are matched only in traversal order.
      if (exact == ids.end() && (label == names.end() || label->first.empty() ||
                                 label->second.size() != 1))
        continue;
      const auto &options = exact == ids.end() ? label->second : exact->second;
      std::optional<Index> chosen;
      for (Index j = 0; j < options.size(); ++j) {
        const auto candidate =
            reverse ? options[options.size() - 1 - j] : options[j];
        if (calls.empty() || (reverse ? candidate < calls.back().row
                                      : candidate > calls.back().row)) {
          chosen = candidate;
          break;
        }
      }
      if (chosen)
        calls.push_back({*chosen, i, station.arrival, station.departure,
                         station.stopping, station.object_id});
    }
    return calls;
  }
};

} // namespace

Diagram Project::diagram(std::string_view name, std::string_view reference,
                         std::optional<Date> day) const {
  const auto line =
      std::find_if(lines.begin(), lines.end(), [&](const auto &item) {
        return key(item.name) == key(name);
      });
  if (line == lines.end())
    throw std::invalid_argument("unknown project line " + std::string(name));
  navigation::Calendar calendar;
  if (day) {
    if (!day->ok())
      throw std::invalid_argument("invalid diagram date");
    calendar.load(content.find(installed->map_folder, "Holidays.txt"));
  }
  const auto active = [&](const Tour &tour) {
    return !day || calendar.valid(static_cast<int>(tour.days),
                                  std::chrono::sys_days(*day));
  };
  std::map<Pattern, Schedule> cache;
  std::size_t total = 0;
  const Schedule *base = nullptr;
  for (const auto &tour : line->tours)
    if (active(tour))
      for (const auto &dep : tour.trips) {
        auto [it, fresh] = cache.try_emplace({key(dep.trip), dep.profile});
        if (!fresh)
          continue;
        it->second = schedule({dep.trip, dep.profile, 0});
        total += it->second.stops.size();
        if (total > 250000)
          throw std::invalid_argument("diagram pattern limit exceeded");
        if (!reference.empty() && key(dep.trip) != key(reference))
          continue;
        if (!base || it->second.stops.size() > base->stops.size())
          base = &it->second;
      }
  if (!base || base->stops.size() < 2)
    throw std::invalid_argument(
        "no active reference trip with at least two stops");
  Diagram result;
  result.title = line->name + "   ·   " + to_utf8(base->stops.front().name) +
                 " → " + to_utf8(base->stops.back().name);
  if (day) {
    std::ostringstream stamp;
    stamp << std::setfill('0') << int(day->year()) << '-' << std::setw(2)
          << unsigned(day->month()) << '-' << std::setw(2)
          << unsigned(day->day());
    result.title += "   ·   " + stamp.str();
  }
  Rows rows;
  for (const auto &stop : base->stops) {
    const auto label = to_utf8(stop.name);
    rows.ids[stop.object_id].push_back(result.rows.size());
    rows.names[key(label)].push_back(result.rows.size());
    result.rows.push_back(
        {stop.object_id, label, stop.distance - base->stops.front().distance});
  }
  total = 0;
  std::map<Pattern, std::vector<Diagram::Call>> alignments;
  for (Index i = 0; i < line->tours.size(); ++i) {
    const auto &tour = line->tours[i];
    if (!active(tour))
      continue;
    float previous = 0, rollover = 0;
    for (Index j = 0; j < tour.trips.size(); ++j) {
      const auto &departure = tour.trips[j];
      if (!std::isfinite(departure.start) || departure.start < 0 ||
          departure.start > 172800)
        throw std::invalid_argument("invalid diagram departure time");
      const Pattern pattern{key(departure.trip), departure.profile};
      const auto &service = cache.at(pattern);
      const auto origin =
          service.stops.empty() ? 0 : service.stops.front().departure;
      if (departure.start >= 86400)
        rollover = 0;
      if (j && departure.start + origin + rollover < previous - 43200)
        rollover += 86400;
      const auto offset = departure.start + rollover;
      previous = offset + origin;
      auto [it, fresh] = alignments.try_emplace(pattern);
      if (fresh) {
        auto forward = rows.match(service, false),
             back = rows.match(service, true);
        it->second = forward.size() >= back.size() ? std::move(forward)
                                                   : std::move(back);
      }
      const auto &matched = it->second;
      result.unmatched += service.stops.size() - matched.size();
      if (matched.size() < 2) {
        ++result.omitted;
        continue;
      }
      total += matched.size();
      if (total > 250000)
        throw std::invalid_argument("diagram call limit exceeded");
      auto &run = result.runs.emplace_back(
          Diagram::Run{i, j, tour.name + " · " + departure.trip, matched});
      for (auto &call : run.calls) {
        call.arrival += offset;
        call.departure += offset;
      }
    }
  }
  if (result.runs.empty())
    throw std::invalid_argument("no matching trips on diagram");
  return result;
}

std::string Diagram::svg() const {
  if (rows.size() < 2 || runs.empty())
    throw std::invalid_argument("empty space-time diagram");
  float begin = std::numeric_limits<float>::max(), finish = 0;
  for (const auto &run : runs)
    for (const auto &call : run.calls) {
      if (call.row >= rows.size() || !std::isfinite(call.arrival) ||
          !std::isfinite(call.departure) || call.arrival < 0 ||
          call.departure > 259200 || call.departure < call.arrival - .02f)
        throw std::invalid_argument("invalid diagram call");
      begin = std::min(begin, call.arrival);
      finish = std::max(finish, call.departure);
    }
  if (begin > finish)
    throw std::invalid_argument("empty diagram time range");
  const float tick = finish - begin > 21600  ? 1800.f
                     : finish - begin > 5400 ? 900.f
                                             : 300.f;
  begin = tick * std::floor(begin / tick);
  finish = tick * std::ceil(finish / tick);
  finish = std::max(begin + tick, finish);
  const float left = 294, top = 111,
              plot = std::max(880.f, (finish - begin) * 87 / tick),
              right = left + plot;
  const float width = right + 52;
  const auto x = [&](float time) {
    return left + plot * (time - begin) / (finish - begin);
  };
  std::vector<float> y{top};
  const float distance = std::max(1.f, rows.back().metres);
  for (Index i = 1; i < rows.size(); ++i) {
    const auto gap = rows[i].metres - rows[i - 1].metres;
    y.push_back(y.back() + std::max(25.f, 510.f * gap / distance));
  }
  const float bottom = y.back(), height = bottom + 99;
  std::ostringstream out;
  out << std::fixed << std::setprecision(2);
  out << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " << width
      << ' ' << height << "\" width=\"" << width << "\" height=\"" << height
      << "\" role=\"img\">\n"
      << "<title>" << xml(title) << "</title>\n"
      << "<desc>Time advances to the right. Rows follow a reference trip. "
         "Dashed lines skip unmatched stations.</desc>\n"
      << "<rect width=\"100%\" height=\"100%\" fill=\"#fafbff\"/>\n"
      << "<defs><clipPath id=\"names\"><rect x=\"28\" y=\"84\" width=\"185\" "
         "height=\""
      << bottom << "\"/></clipPath></defs>\n"
      << "<g font-family=\"DejaVu Sans,sans-serif\" font-size=\"12\" "
         "fill=\"#172c40\">\n"
      << "<text x=\"28\" y=\"33\" font-size=\"19\" font-weight=\"bold\">"
      << xml(title) << "</text>\n"
      << "<text x=\"28\" y=\"57\">" << runs.size() << " departures   ·   "
      << rows.size() << " reference stops   ·   " << omitted
      << " omitted trips   ·   " << unmatched << " unmatched stops</text>\n"
      << "<text x=\"28\" y=\"87\">Station</text><text x=\"270\" y=\"87\" "
         "text-anchor=\"end\">Metres</text>\n";
  for (float t = begin; t <= finish; t += tick) {
    const auto col = x(t);
    out << "<path d=\"M" << col << ' ' << top << " V" << bottom
        << "\" stroke=\"" << (std::fmod(t, 3600.f) == 0 ? "#b3c6d5" : "#dae3eb")
        << "\"/>\n";
    for (const float label : {87.f, bottom + 23})
      out << "<text x=\"" << col << "\" y=\"" << label
          << "\" text-anchor=\"middle\">" << clock(t) << "</text>\n";
  }
  for (Index i = 0; i < rows.size(); ++i) {
    const auto &row = rows[i];
    out << "<path d=\"M" << left << ' ' << y[i] << " H" << right
        << "\" stroke=\"#c5d4e2\"/>\n"
        << "<text x=\"28\" y=\"" << y[i] + 4
        << "\" clip-path=\"url(#names)\"><title>" << xml(row.name) << " (#"
        << row.id << ")</title>" << xml(row.name) << "</text>\n"
        << "<text x=\"270\" y=\"" << y[i] + 4 << "\" text-anchor=\"end\">"
        << std::lround(row.metres) << "</text>\n";
  }
  static constexpr std::string_view colors[] = {
      "#016b85", "#ca4e18", "#6844a4", "#177452", "#924568", "#485d9a"};
  for (const auto &run : runs) {
    const auto color = colors[run.tour % std::size(colors)];
    out << "<g stroke=\"" << color << "\" fill=\"" << color
        << "\" stroke-width=\"1.6\"><title>" << xml(run.name) << " · tour "
        << run.tour << " trip " << run.trip << "</title>\n";
    for (Index j = 0; j < run.calls.size(); ++j) {
      const auto &call = run.calls[j];
      if (j) {
        const auto &last = run.calls[j - 1];
        out << "<path fill=\"none\" d=\"M" << x(last.departure) << ' '
            << y[last.row] << " L" << x(call.arrival) << ' ' << y[call.row]
            << "\"";
        if (last.sequence + 1 != call.sequence)
          out << " stroke-dasharray=\"4 4\"";
        out << "/>\n";
      }
      if (call.departure > call.arrival + .02f)
        out << "<path d=\"M" << x(call.arrival) << ' ' << y[call.row] << " H"
            << x(call.departure) << "\" stroke-width=\"3.6\"/>\n";
      out << "<circle cx=\"" << x(call.arrival) << "\" cy=\"" << y[call.row]
          << "\" r=\"2.6\"" << (call.stopping == 2 ? " fill=\"#fafbff\"" : "")
          << "><title>" << xml(rows[call.row].name) << " (#" << call.station
          << ") · " << clock(call.arrival) << " – " << clock(call.departure)
          << (call.stopping == 2 ? " · pass" : "") << "</title></circle>\n";
    }
    out << "</g>\n";
  }
  out << "<text x=\"28\" y=\"" << bottom + 56
      << "\">Service-day time   ·   Colour by tour   ·   Filled point for a "
         "stop   ·   Open point for a pass   ·   Horizontal bar for "
         "dwell</text>\n"
      << "<text x=\"28\" y=\"" << bottom + 77
      << "\">Dashed spans skip unmatched stations. Opposite platforms can "
         "share a unique name. Short station gaps are expanded.</text>\n"
      << "</g>\n</svg>\n";
  return out.str();
}

} // namespace openbus::timetable
