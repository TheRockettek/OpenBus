#pragma once

#include "omsi.hpp"
#include "scene.hpp"

#include <map>
#include <span>

namespace openbus::assets {

// A constant or a read-only script input. Variable names are already folded.
struct EmitterValue {
    float constant = 0;
    std::string variable;
    float read(const Numbers& vars) const;
};

struct EmitterRange {
    EmitterValue mean, variation;
};

struct Emitter {
    Point3 position{}, direction{0,1,0};
    EmitterRange speed, frequency, lifetime, drag, gravity, size, growth, alpha;
    EmitterRange alpha_end, duration;
    std::array<EmitterRange,3> color;
    float distance = 100;
    int lod = -1;
    bool emissive = false, constant_spread = false;
    bool attached = false, burst = false, hsv = false;
    Emitter() {
        duration.mean.constant = -1;
        drag.mean.constant = alpha.mean.constant = 1;
        for (auto& channel : color) channel.mean.constant = 1;
    }
    bool supported() const { return !attached && !burst && !hsv && lod <= 0; }
};

struct Particle {
    Point3 position{}, velocity{}, color{};
    float radius = 0, opacity = 0, rotation = 0, aspect = 1;
    bool emissive = false;
private:
    friend class ParticleSystem;
    float age = 0, lifetime = 0, drag = 0, gravity = 0, size = 0, growth = 0;
    float start = 0, end = 0, spin = 0;
};

// One per simulation presentation, never shared through a cached Model.
// Call begin once per tick, then emit once for each source. Particles remain
// in world space after the emitting object moves or leaves the scene.
class ParticleSystem {
public:
    static constexpr std::size_t max_particles = 2048;
    void clear();
    void begin(float dt, Point3 observer, Point3 wind);
    void emit(std::span<const Emitter> emitters, const Numbers& vars, const Mat4& world,
              std::uint64_t source, Point3 velocity = {}, bool steady = false);
    std::span<const Particle> particles() const { return active_; }
private:
    struct Cursor {
        Point3 previous{};
        std::uint64_t frame = 0;
        std::uint32_t seed = 0;
        float phase = 0, elapsed = 0, duration = -1;
        float uniform();
        float sample(const EmitterRange&, const Numbers&);
    };
    std::map<std::pair<std::uint64_t,std::size_t>, Cursor> cursors_;
    std::vector<Particle> active_;
    std::uint64_t frame_ = 0;
    Point3 observer_{}, wind_{};
    float dt_ = 0;
    bool integrate(Particle& p, float dt) const;
};

} // namespace openbus::assets
