#include "multiplayer.hpp"
#include "log.hpp"
#include "platform/multiplayer.hpp"
#include "platform/platform.hpp"
#include "session.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <mutex>
#include <numbers>
#include <sstream>
#include <thread>
#include <unordered_map>

namespace openbus::app {
namespace {
using Clock = std::chrono::steady_clock;
constexpr float degree = std::numbers::pi_v<float> / 180;
std::string field(std::string text) {
  std::replace_if(
      text.begin(), text.end(),
      [](unsigned char c) { return c < 32 || c == 127; }, ' ');
  if (text.size() > 160) {
    std::size_t n = 160;
    while (n && (static_cast<unsigned char>(text[n]) & 192) == 128)
      --n;
    text.resize(n);
  }
  return text;
}
template <class T> bool number(std::string_view text, T &value) {
  const auto [end, ec] =
      std::from_chars(text.data(), text.data() + text.size(), value);
  return ec == std::errc{} && end == text.data() + text.size() &&
         std::isfinite(value);
}
} // namespace
Mat4 RemoteBus::pose() const {
  return Mat4::translation(position) *
         Mat4::rotation({0, 1, 0}, heading * degree);
}
std::string RemoteBus::details() const {
  return name + " | " + vehicle + " | " +
         std::to_string(std::lround(speed * 3.6f)) + " km/h | " +
         std::to_string(pax) + " pax | " +
         (total ? line + " " + std::to_string(completed) + "/" +
                      std::to_string(total) + " " + next
                : "Free drive") +
         (horn ? " | Horn" : "");
}

std::string presence_pose(const Session &sim, std::string_view map_id,
                          std::string_view name, Point3 origin, bool horn) {
  const auto &s = sim.state();
  const auto &route = sim.route;
  const auto &spec = sim.bus->spec();
  std::string vehicle = spec.make;
  if (!spec.model.empty()) {
    if (!vehicle.empty())
      vehicle += ' ';
    vehicle += spec.model;
  }
  if (vehicle.empty())
    vehicle = "Unknown bus";
  const auto position = s.position + origin;
  const auto forward = s.transform().vector({0, 0, 1});
  const float angle =
      std::fmod(std::atan2(forward.x, forward.z) / degree + 360.f, 360.f);
  unsigned completed = 0, total = 0;
  std::string next;
  for (std::size_t i = 0; i < route.stands.size(); ++i) {
    if (!route.active_stop(i) || route.waypoint(i))
      continue;
    ++total;
    if (route.complete || i < route.index || (i == route.index && route.served))
      ++completed;
    else if (next.empty())
      next = route.stands[i].stop.name;
  }
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out.precision(9);
  out << map_id << '\t' << field(std::string(name)) << '\t'
      << field(sim.options.player_name) << '\t' << field(vehicle) << '\t'
      << field(s.line) << '\t' << field(next) << '\t' << position.x << '\t'
      << position.y << '\t' << position.z << '\t' << angle << '\t'
      << std::abs(s.speed) << '\t' << route.onboard << '\t' << completed << '\t'
      << total << '\t' << horn << '\t'
      << model_id(sim.selection.vehicle.bus, sim.content);
  return out.str();
}

std::vector<RemoteBus> parse_peers(std::string_view input, Point3 origin) {
  std::vector<RemoteBus> result;
  while (!input.empty() && result.size() < 64) {
    const auto newline = input.find('\n');
    if (newline == input.npos)
      break;
    auto row = input.substr(0, newline);
    input.remove_prefix(newline + 1);
    // The optional final field is the relay's receipt time in microseconds.
    std::uint64_t stamp{};
    if (std::ranges::count(row, '\t') == 15) {
      const auto last = row.rfind('\t');
      if (!number(row.substr(last + 1), stamp) || !stamp)
        continue;
      row = row.substr(0, last);
    }
    std::array<std::string_view, 15> f{};
    bool valid = true;
    for (auto &part : f) {
      const auto end = row.find('\t');
      part = row.substr(0, end);
      if (part.size() > 160 || (end == row.npos) != (&part == &f.back())) {
        valid = false;
        break;
      }
      row.remove_prefix(part.size() + (end != row.npos));
    }
    RemoteBus p;
    if (!valid || f[0].size() != 24 ||
        f[0].find_first_not_of("0123456789abcdef") != f[0].npos ||
        !number(f[5], p.position.x) || !number(f[6], p.position.y) ||
        !number(f[7], p.position.z) || !number(f[8], p.heading) ||
        !number(f[9], p.speed) || !number(f[10], p.pax) ||
        !number(f[11], p.completed) || !number(f[12], p.total) ||
        p.completed > p.total || p.speed < 0 || p.speed > 200 ||
        length(p.position) > 2e7f || (f[13] != "true" && f[13] != "false") ||
        p.heading < 0 || p.heading > 360)
      continue;
    p.timestamp = static_cast<double>(stamp) / 1e6;
    p.id = f[0];
    p.name = f[1];
    p.vehicle = f[2];
    p.line = f[3];
    p.next = f[4];
    p.horn = f[13] == "true";
    p.model = f[14];
    p.position = p.position - origin;
    result.push_back(std::move(p));
  }
  return result;
}

void RemoteMotion::push(const RemoteBus &bus, double arrival) {
  const double time = bus.timestamp > 0 ? bus.timestamp : arrival;
  if (!samples.empty()) {
    const auto &last = samples.back();
    const double dt = time - last.time;
    if (dt <= 0 && dt >= -.75)
      return;
    if (std::abs(dt) > .75 || arrival - received > .75 ||
        length(bus.position - last.position) > 30) {
      samples.clear();
    } else {
      // Slew the playback clock instead of restarting a blend on each reply.
      jitter += .125 * (std::abs(arrival - received - dt) - jitter);
      const double delay = std::clamp(.15 + 2 * jitter, .15, .35);
      offset += std::clamp(arrival - time + delay - offset, -.005, .005);
    }
  }
  if (samples.empty()) {
    jitter = 0;
    offset = arrival - time + .15;
  }
  received = arrival;
  samples.push_back({time, bus.position, bus.heading, bus.speed});
  if (samples.size() > 8)
    samples.pop_front();
}

bool RemoteMotion::sample(RemoteBus &bus, double now) const {
  if (samples.empty() || now - received > 3)
    return false;
  const double time = now - offset;
  const auto &first = samples.front();
  if (samples.size() == 1 || time <= first.time) {
    bus.position = first.position;
    bus.heading = first.heading;
    return true;
  }
  auto next = std::ranges::lower_bound(samples, time, {}, &Sample::time);
  if (next == samples.end())
    --next;
  const auto &b = *next, &a = *std::prev(next);
  const float dt = static_cast<float>(b.time - a.time);
  const auto delta = b.position - a.position;
  const float turn = std::remainder(b.heading - a.heading, 360.f);
  // Speed is unsigned. Infer reversing from travel and bound the tangents
  // by the chord so stale speed reports cannot launch a stationary bus.
  const auto tangent = [&](const Sample &s) {
    const float angle = s.heading * degree;
    Point3 direction{std::sin(angle), 0, std::cos(angle)};
    const float sign =
        direction.x * delta.x + direction.z * delta.z < 0 ? -1.f : 1.f;
    auto v = direction * (sign * std::min(s.speed * dt, 1.5f * length(delta)));
    v.y = std::clamp(delta.y, -s.speed * dt, s.speed * dt);
    return v;
  };
  if (time > b.time) {
    const float extra = std::min(.12f, static_cast<float>(time - b.time));
    bus.position = b.position + tangent(b) * (extra / dt);
    bus.heading = b.heading + std::clamp(turn / dt, -90.f, 90.f) * extra;
    return true;
  }
  const float t = static_cast<float>((time - a.time) / (b.time - a.time));
  const float u = 1 - t;
  bus.position = a.position + delta * (t * t * (3 - 2 * t)) +
                 (tangent(a) * u - tangent(b) * t) * (t * u);
  bus.heading = a.heading + turn * t;
  return true;
}

struct Multiplayer::Data {
  std::string url, id, name;
  Point3 origin;
  std::mutex mutex;
  std::string latest;
  bool tap = false;
  Clock::time_point published{};
  std::vector<RemoteBus> current;
  std::unordered_map<std::string, RemoteMotion> motion;
  std::jthread worker;

  explicit Data(const Session &sim) : url(sim.options.multiplayer) {
    const auto &land = sim.landscape;
    name = platform::utf8(sim.selection.map.filename());
    id = network_map_id(land.map, name, sim.options.map_revision);
    origin = tile_origins(land.map, 0).at(land.map.spawns.at(land.start).tile);
    worker = std::jthread([this](std::stop_token stop) { run(stop); });
  }
  void run(std::stop_token stop) {
    std::string token, pose;
    bool offline = false;
    auto deadline = Clock::now();
    while (!stop.stop_requested()) {
      std::this_thread::sleep_until(
          std::min(deadline, Clock::now() + std::chrono::milliseconds(100)));
      const auto now = Clock::now();
      if (now < deadline)
        continue;
      deadline = now + std::chrono::milliseconds(100);
      bool leave = false;
      {
        std::lock_guard lock(mutex);
        if (latest.empty())
          continue;
        leave = now - published > std::chrono::seconds(2);
        if (leave && token.empty())
          continue;
        pose = latest;
        tap = false;
      }
      try {
        const auto response =
            platform::exchange_presence(url, token, pose, leave);
        if (response.empty()) {
          token.clear();
          continue;
        }
        const auto line = response.find('\n');
        if (line != 40 || response.substr(0, line).find_first_not_of(
                              "0123456789abcdef") != std::string::npos)
          throw std::runtime_error("Invalid multiplayer reply");
        token = response.substr(0, line);
        auto peers =
            parse_peers(std::string_view(response).substr(line + 1), origin);
        std::lock_guard lock(mutex);
        const double arrival =
            std::chrono::duration<double>(Clock::now().time_since_epoch())
                .count();
        std::erase_if(motion, [&](const auto &item) {
          return std::ranges::find(peers, item.first, &RemoteBus::id) ==
                 peers.end();
        });
        for (const auto &peer : peers)
          motion[peer.id].push(peer, arrival);
        current = std::move(peers);
        offline = false;
      } catch (const std::exception &e) {
        if (!offline)
          log::write(log::Level::Warn, "multiplayer", e.what());
        offline = true;
        deadline = Clock::now() + std::chrono::seconds(2);
      }
    }
    if (!token.empty())
      try {
        platform::exchange_presence(url, token, pose, true);
      } catch (const std::exception &) {
      }
  }
};
Multiplayer::Multiplayer(const Session &sim)
    : data(std::make_unique<Data>(sim)) {}
Multiplayer::~Multiplayer() = default;
void Multiplayer::update(Session &sim) {
  auto &d = *data;
  const auto now = Clock::now();
  std::lock_guard lock(d.mutex);
  d.tap |= sim.horn_tap;
  d.latest = presence_pose(sim, d.id, d.name, d.origin, sim.horn_down || d.tap);
  d.published = now;
  sim.horn_tap = false;
}

void Multiplayer::present(Session &sim) {
  auto &d = *data;
  std::lock_guard lock(d.mutex);
  const double now =
      std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
  sim.peers = d.current;
  std::erase_if(sim.peers, [&](RemoteBus &bus) {
    return !d.motion.at(bus.id).sample(bus, now);
  });
}
} // namespace openbus::app
