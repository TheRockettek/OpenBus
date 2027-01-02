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

struct Multiplayer::Data {
  std::string url, id, name;
  Point3 origin;
  std::mutex mutex;
  std::string latest;
  bool tap = false;
  Clock::time_point sent{}, received{}, published{};
  std::vector<RemoteBus> previous, current;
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
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      const auto now = Clock::now();
      if (now < deadline)
        continue;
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
      deadline = now + std::chrono::milliseconds(200);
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
        previous = std::move(current);
        current = std::move(peers);
        received = Clock::now();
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
  const bool publish =
      now - d.sent >= std::chrono::milliseconds(100) || sim.horn_tap;
  std::lock_guard lock(d.mutex);
  if (publish) {
    d.tap |= sim.horn_tap;
    d.latest =
        presence_pose(sim, d.id, d.name, d.origin, sim.horn_down || d.tap);
    d.published = d.sent = now;
    sim.horn_tap = false;
  }
  sim.peers.clear();
  if (now - d.received > std::chrono::seconds(3))
    return;
  const auto fraction = std::clamp(
      std::chrono::duration<float>(now - d.received).count() * 5.f, 0.f, 1.f);
  sim.peers = d.current;
  for (auto &bus : sim.peers) {
    const auto old = std::ranges::find(d.previous, bus.id, &RemoteBus::id);
    if (old == d.previous.end() || length(bus.position - old->position) > 30)
      continue;
    bus.position = old->position + (bus.position - old->position) * fraction;
    bus.heading = old->heading +
                  std::remainder(bus.heading - old->heading, 360.f) * fraction;
  }
}
} // namespace openbus::app
