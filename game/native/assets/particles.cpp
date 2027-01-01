#include "particles.hpp"

#include <algorithm>
#include <numbers>
#include <stdexcept>

namespace openbus::assets {
namespace {

bool finite(Point3 p) {
  return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

std::uint32_t seed(std::uint64_t id, std::size_t index) {
  auto n =
      static_cast<std::uint32_t>(id) ^ static_cast<std::uint32_t>(id >> 32);
  n += 0x9e3779b9u * (static_cast<std::uint32_t>(index) + 1);
  n = (n ^ (n >> 16)) * 0x7feb352du;
  n = (n ^ (n >> 15)) * 0x846ca68bu;
  return n ^ (n >> 16);
}

} // namespace

float EmitterValue::read(const Numbers &vars) const {
  if (variable.empty())
    return std::isfinite(constant) ? constant : 0;
  const auto it = vars.find(variable);
  return it != vars.end() && std::isfinite(it->second) ? it->second : 0;
}

float ParticleSystem::Cursor::uniform() {
  seed = seed * 1664525u + 1013904223u;
  return static_cast<float>(seed >> 8) / 16777216.f;
}

float ParticleSystem::Cursor::sample(const EmitterRange &range,
                                     const Numbers &vars) {
  const float mean = range.mean.read(vars), spread = range.variation.read(vars);
  const float result = spread == 0 ? mean : mean + (2 * uniform() - 1) * spread;
  return std::isfinite(result) ? result : 0;
}

void ParticleSystem::clear() {
  active_.clear();
  cursors_.clear();
  frame_ = 0;
  dt_ = 0;
}

bool ParticleSystem::integrate(Particle &p, float dt) const {
  p.age += dt;
  if (p.age >= p.lifetime)
    return false;
  // Solve dv/dt = -k(v-wind) + acceleration exactly at constant wind.
  // The series avoids cancellation for nearly drag-free emitters.
  const auto u = p.drag * dt;
  const float loss = -std::expm1(-u);
  const float vtime =
      u < .001f ? dt * (1 - u * .5f + u * u / 6) : loss / p.drag;
  const float atime =
      u < .001f ? dt * dt * (.5f - u / 6 + u * u / 24) : (dt - vtime) / p.drag;
  const auto relative = p.velocity - wind_;
  const Point3 acceleration{0, -9.81f * p.gravity, 0};
  p.position += wind_ * dt + relative * vtime + acceleration * atime;
  p.velocity += acceleration * vtime - relative * loss;
  p.rotation += dt * p.spin;
  p.radius = std::clamp((p.size + p.growth * p.age) * .5f, 0.f, 12.f);
  p.opacity =
      std::clamp(std::lerp(p.start, p.end, p.age / p.lifetime), 0.f, 1.f);
  return finite(p.position) && finite(p.velocity) &&
         (p.radius > 0 || p.growth > 0);
}

void ParticleSystem::begin(float dt, Point3 observer, Point3 wind) {
  if (!(dt >= 0) || !std::isfinite(dt) || !finite(observer) || !finite(wind))
    throw std::invalid_argument("invalid particle input");
  if (dt > 5) {
    clear();
    dt = 0;
  } // do not replay a long interval after a seek
  dt_ = dt;
  observer_ = observer;
  wind_ = {std::clamp(wind.x, -100.f, 100.f), 0,
           std::clamp(wind.z, -100.f, 100.f)};
  ++frame_;
  std::erase_if(cursors_, [&](const auto &pair) {
    return pair.second.frame + 1 < frame_;
  });
  std::erase_if(active_, [&](auto &p) { return !integrate(p, dt); });
}

void ParticleSystem::emit(std::span<const Emitter> emitters,
                          const Numbers &vars, const Mat4 &world,
                          std::uint64_t source, Point3 velocity, bool steady) {
  if (!frame_ || !finite(velocity))
    return;
  constexpr auto turn = 2 * std::numbers::pi_v<float>;
  for (std::size_t i = 0; i < emitters.size() && active_.size() < max_particles;
       ++i) {
    const auto &e = emitters[i];
    if (!e.supported())
      continue;
    const auto position = world.point(e.position);
    if (!finite(position) || !(length(position - observer_) <= e.distance))
      continue;
    const auto id = std::pair{source, i};
    if (cursors_.size() >= 4096 && !cursors_.contains(id))
      continue;
    auto [entry, fresh] = cursors_.try_emplace(id);
    auto &cursor = entry->second;
    if (cursor.frame == frame_)
      continue;
    cursor.frame = frame_;
    if (fresh) {
      cursor.seed = seed(source, i);
      cursor.phase = cursor.uniform();
      cursor.duration = cursor.sample(e.duration, vars);
    }
    const auto previous = fresh ? position - velocity * dt_ : cursor.previous;
    cursor.previous = position;
    if (cursor.duration >= 0 && cursor.elapsed >= cursor.duration)
      continue;
    const auto remaining =
        cursor.duration >= 0 ? cursor.duration - cursor.elapsed : dt_;
    const float step = std::min(dt_, remaining);
    cursor.elapsed += step;
    const float frequency =
        std::clamp(cursor.sample(e.frequency, vars), 0.f, 500.f);
    if (frequency == 0)
      continue;
    // Fixed scenery can enter the streamed set with an established
    // plume. A moving vehicle starts at its first observed position.
    const bool warm = fresh && steady && cursor.duration < 0;
    const float history =
        warm ? std::clamp(e.lifetime.mean.read(vars), step, 5.f) : step;
    const float total = cursor.phase + history * frequency;
    const float count = std::floor(total);
    cursor.phase = total - count;
    const auto n = static_cast<unsigned>(std::min(count, 100.f));
    if (!n)
      continue;
    const auto direction = normalized(world.vector(e.direction));
    for (unsigned j = 0; j < n && active_.size() < max_particles; ++j) {
      const float age =
          (cursor.phase + static_cast<float>(j)) / frequency + (dt_ - step);
      Particle p;
      p.lifetime = std::clamp(cursor.sample(e.lifetime, vars), 0.f, 30.f);
      if (age >= p.lifetime)
        continue;
      const auto fraction = dt_ > 0 ? std::clamp(age / dt_, 0.f, 1.f) : 0;
      p.position = position + (previous - position) * fraction;
      const float speed = std::clamp(e.speed.mean.read(vars), -150.f, 150.f);
      const float deviation =
          std::clamp(e.speed.variation.read(vars), 0.f, 100.f);
      const Point3 noise{cursor.uniform() * 2 - 1, cursor.uniform() * 2 - 1,
                         cursor.uniform() * 2 - 1};
      const auto spread = e.constant_spread ? normalized(noise) : noise;
      p.velocity = velocity + direction * speed + spread * deviation;
      p.drag =
          -20 * std::log(std::clamp(cursor.sample(e.drag, vars), .1f, 1.f));
      p.gravity = std::clamp(cursor.sample(e.gravity, vars), -10.f, 10.f);
      p.size = std::clamp(cursor.sample(e.size, vars), 0.f, 24.f);
      p.growth = std::clamp(cursor.sample(e.growth, vars), -24.f, 24.f);
      p.start = std::clamp(cursor.sample(e.alpha, vars), 0.f, 8.f);
      p.end = std::clamp(cursor.sample(e.alpha_end, vars), 0.f, 8.f);
      if (p.start == 0 && p.end == 0)
        continue;
      const auto channel = [&](unsigned k) {
        return std::clamp(cursor.sample(e.color[k], vars), 0.f, 1.f);
      };
      p.color = {channel(0), channel(1), channel(2)};
      p.emissive = e.emissive;
      p.rotation = cursor.uniform() * turn;
      p.spin = cursor.uniform() - .5f;
      p.aspect = .87f + .26f * cursor.uniform();
      if (integrate(p, age))
        active_.push_back(p);
    }
  }
}

} // namespace openbus::assets
