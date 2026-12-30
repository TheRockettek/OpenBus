#include "live.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <list>
#include <map>
#include <numbers>
#include <stdexcept>
#include <unordered_map>

namespace openbus::actors {
namespace {
int rounded(float value, float lo, float hi, float scale) {
  if (!std::isfinite(value))
    throw std::invalid_argument("nonfinite actor movement");
  return static_cast<int>(std::round(std::clamp(value, lo, hi) * scale));
}

struct Target {
  int x = 0, y = 0, z = 0;
  bool operator==(const Target &) const = default;

  explicit Target(Point3 p = {})
      : x(rounded(p.x, -2, 2, 1000)), y(rounded(p.y, -2, 3, 1000)),
        z(rounded(p.z, -2, 2, 1000)) {}
  Point3 point() const {
    return {static_cast<float>(x) * .001f, static_cast<float>(y) * .001f,
            static_cast<float>(z) * .001f};
  }
};

// Quantize before computing the pose. A cache entry must be independent
// of which rider or frame happened to request it first.
struct Key {
  Role role;
  int phase = 0, room = 250, seat = 0, steering = 0;
  Target left, right;
  bool operator==(const Key &) const = default;

  Key(const Rig &rig, const Movement &m, float ratio) : role(m.role) {
    if (role == Role::Walking) {
      // Nearby and mid-distance walkers need the full gait cadence.
      // Keep a coarser cache only for small distant figures.
      const int step = ratio < .035f ? 2 : 1;
      phase = (step * rounded(m.phase - std::floor(m.phase), 0, 1,
                              static_cast<float>(48 / step))) %
              48;
    }
    const int height = rounded(m.room, 0, 2.5f, 100);
    if (height < rounded(rig.height(), 0, 2.5f, 100))
      room = height;
    if (role == Role::Driver || role == Role::Seated)
      seat = rounded(m.seat, 0, 2.5f, 100);
    if (role == Role::Driver) {
      steering = rounded(m.steer, -1, 1, 32);
      const auto hands = m.wheel.grips(static_cast<float>(steering) / 32);
      left = Target(hands[0]);
      right = Target(hands[1]);
    } else if (role == Role::Buyer) {
      right = Target(m.counter);
      left = Target(m.gaze);
    }
  }

  Pose evaluate(const Rig &rig) const {
    Actions a;
    a.activity = (role == Role::Seated || role == Role::Driver) ? Activity::Sit
                 : role == Role::Walking ? Activity::Walk
                                         : Activity::Stay;
    a.room = static_cast<float>(room) * .01f;
    a.seat = static_cast<float>(seat) * .01f;
    a.cycle = static_cast<float>(phase) / 48;
    a.stride = rig.stride();
    if (role == Role::Buyer) {
      a.target = right.point();
      if (a.target.z > 0 && a.target.y > .2f) {
        a.reach = true;
        a.right_handed = a.target.x >= -.08f;
      }
    }
    auto pose = rig.activity(a);
    if (role == Role::Buyer && left.y > 0) {
      constexpr float degrees = 180 / std::numbers::pi_v<float>;
      const auto eyes =
          rig.palette(pose)[9].point(rig.joints().neck + Point3{0, .13f, 0});
      const auto direction = left.point() - eyes;
      pose.degrees[6] = std::clamp(
          degrees * std::atan2(direction.x, direction.z), -55.f, 55.f);
      pose.degrees[7] = std::clamp(
          -degrees *
              std::atan2(direction.y, std::hypot(direction.x, direction.z)),
          -25.f, 25.f);
    }
    if (role == Role::Driver) {
      pose.degrees[slot(19)] = static_cast<float>(steering) * .5f;
      // Local steering targets are relative to the seat. The solver
      // operates at floor height, before the presentation offset.
      const Point3 seat_above_floor{0, a.seat, 0};
      const auto l = left.point() + seat_above_floor,
                 r = right.point() + seat_above_floor;
      // A nearly horizontal wheel can place a hand beyond reach
      // from an upright seat. Lean from the waist before moving
      // the arms. Counter-rotate the head to keep a level gaze.
      const auto &joints = rig.joints();
      const auto initial = rig.palette(pose);
      const float reach =
          length(joints.elbow - joints.shoulder) +
          length(rig.finger(initial, true) - initial[7].point(joints.elbow)) -
          .035f;
      const auto shoulder = joints.shoulder;
      const Point3 opposite{-shoulder.x, shoulder.y, shoulder.z};
      // Solve the waist bend continuously across nearby steering
      // samples. Retain a small elbow bend at normal reach.
      float lo = 4, hi = 24;
      for (int i = 0; i < 8; ++i) {
        auto trial = pose;
        const float mid = (lo + hi) * .5f;
        trial.degrees[slot(8)] += mid;
        const auto torso = rig.palette(trial)[9];
        if (std::max(length(l - torso.point(opposite)),
                     length(r - torso.point(shoulder))) > reach)
          lo = mid;
        else
          hi = mid;
      }
      auto best = pose;
      float distance = std::numeric_limits<float>::max();
      for (float lean = hi;; lean = std::min(24.f, lean + 4)) {
        auto trial = pose;
        trial.degrees[slot(8)] += lean;
        trial.degrees[slot(20)] -= lean;
        rig.reach(trial, l, false);
        rig.reach(trial, r, true);
        const auto palette = rig.palette(trial);
        const float error = std::max(length(l - rig.finger(palette, false)),
                                     length(r - rig.finger(palette, true)));
        if (error < distance) {
          best = trial;
          distance = error;
        }
        if (distance < .003f || lean >= 24)
          break;
      }
      pose = best;
    }
    return pose;
  }
};

std::shared_ptr<LivePose> evaluate(const std::shared_ptr<const Rig> &rig,
                                   const Key &key) {
  auto sample = std::make_shared<LivePose>();
  sample->rig = rig;
  sample->pose = key.evaluate(*rig);
  sample->palette = rig->palette(sample->pose);
  sample->instances = rig->skin(sample->palette);
  if (key.role == Role::Seated || key.role == Role::Driver) {
    sample->vertical_offset = -static_cast<float>(key.seat) * .01f;
  } else {
    // Floor contact is shared by all parts, including hair or glasses.
    // Never lower an isolated upper-body attachment down to foot height.
    auto low = std::numeric_limits<float>::max();
    for (const auto &part : sample->instances)
      for (const auto &v : part.mesh->vertices)
        low = std::min(low, part.transform.point(v.position).y);
    if (std::abs(low) < .2f)
      sample->vertical_offset = -low;
    // The cabin target is measured in floor coordinates. Compensate
    // for the sole correction before solving the final fingertip.
    if (key.role == Role::Buyer && key.right.z > 0 && key.right.y > 200 &&
        std::abs(sample->vertical_offset) > .0001f) {
      auto target = key.right.point();
      target.y -= sample->vertical_offset;
      rig->reach(sample->pose, target, target.x >= -.08f);
      sample->palette = rig->palette(sample->pose);
      sample->instances = rig->skin(sample->palette);
    }
  }
  const auto lift = Mat4::translation({0, sample->vertical_offset, 0});
  for (auto &part : sample->instances)
    part.transform = lift * part.transform;
  return sample;
}

std::size_t geometry_bytes(const LivePose &pose) {
  std::size_t total = 0;
  for (const auto &part : pose.instances)
    total += part.mesh->vertices.size() * sizeof(Vertex) +
             part.mesh->indices.size() * sizeof(std::uint32_t);
  return total;
}
} // namespace

struct Live::Impl {
  explicit Impl(std::size_t bytes) : budget(bytes) {}
  struct CacheKey {
    const Rig *rig;
    Key pose;
    bool operator==(const CacheKey &) const = default;
  };
  struct Hash {
    std::size_t operator()(const CacheKey &key) const noexcept {
      auto value = std::hash<const Rig *>{}(key.rig);
      const auto &p = key.pose;
      for (const int component :
           {static_cast<int>(p.role), p.phase, p.room, p.seat, p.steering,
            p.left.x, p.left.y, p.left.z, p.right.x, p.right.y, p.right.z})
        value = value * 16777619u ^ static_cast<std::size_t>(component);
      return value;
    }
  };
  struct Entry {
    CacheKey key;
    std::shared_ptr<const LivePose> sample;
    std::size_t bytes;
  };
  std::size_t budget;
  std::map<std::filesystem::path,
           std::vector<std::optional<std::shared_ptr<const Rig>>>>
      rigs;
  std::list<Entry> recent;
  std::unordered_map<CacheKey, std::list<Entry>::iterator, Hash> index;
  CacheInfo counts;

  std::shared_ptr<const Rig> source(const assets::Model &model, float ratio) {
    if (!std::isfinite(ratio) || ratio < 0)
      throw std::invalid_argument("invalid human detail ratio");
    const auto &info = model.info();
    std::size_t lod = 0;
    while (lod + 1 < info.lod_thresholds.size() &&
           ratio < info.lod_thresholds[lod])
      ++lod;
    // Lookup by borrowed source path. A temporary path/LOD pair would copy
    // the filesystem path on every actor sample, even on a cache hit.
    auto &levels = rigs.try_emplace(info.source).first->second;
    if (levels.size() <= lod)
      levels.resize(lod + 1);
    auto &entry = levels[lod];
    if (!entry) {
      std::shared_ptr<const Rig> rig;
      try {
        if (auto data = model.human_rig(ratio))
          rig = std::make_shared<Rig>(std::move(*data), info);
      } catch (const std::runtime_error &) {
        // The generic asset path can still draw unattached people.
      }
      if (rig)
        ++counts.rigs;
      else
        ++counts.unavailable;
      entry = std::move(rig);
    }
    return *entry;
  }

  std::shared_ptr<const LivePose>
  sample(const assets::Model &model, float ratio, const Movement &movement) {
    const auto rig = source(model, ratio);
    if (!rig)
      return {};
    const Key key(*rig, movement, ratio);
    const CacheKey cache_key{rig.get(), key};
    // The list keeps LRU eviction deterministic, while the index avoids
    // scanning unrelated human rigs and gait phases for each visible rider.
    if (const auto hit = index.find(cache_key); hit != index.end()) {
      ++counts.hits;
      recent.splice(recent.begin(), recent, hit->second);
      return recent.front().sample;
    }
    auto current = evaluate(rig, key);
    ++counts.builds;
    const auto bytes = geometry_bytes(*current);
    if (bytes > budget)
      return current;
    while (!recent.empty() &&
           (counts.geometry_bytes > budget - bytes || recent.size() >= 4096)) {
      counts.geometry_bytes -= recent.back().bytes;
      ++counts.evictions;
      index.erase(recent.back().key);
      recent.pop_back();
    }
    recent.push_front({cache_key, current, bytes});
    index.emplace(cache_key, recent.begin());
    counts.geometry_bytes += bytes;
    counts.poses = recent.size();
    return current;
  }
};

Live::Live(std::size_t bytes) : impl(std::make_unique<Impl>(bytes)) {}
Live::~Live() = default;

std::shared_ptr<const LivePose> Live::sample(const assets::Model &model,
                                             float ratio,
                                             const Movement &movement) {
  return impl->sample(model, ratio, movement);
}
std::vector<assets::Instance> Live::instances(const assets::Model &model,
                                              float ratio,
                                              const Movement &movement) {
  if (auto posed = sample(model, ratio, movement))
    return posed->instances;
  switch (movement.role) {
  case Role::Driver:
  case Role::Seated:
    return model.seated(ratio);
  case Role::Walking:
    return model.walk(movement.phase, ratio);
  default:
    return model.standing(ratio);
  }
}
CacheInfo Live::info() const { return impl->counts; }
} // namespace openbus::actors
