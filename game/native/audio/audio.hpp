#pragma once

#include "content.hpp"
#include "scene.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace openbus::audio {

// Optional installed speech packs. All points are local head coordinates
// in metres at approximately mouth height. Zero actor ID selects the driver.
struct SpeechConfig {
    std::filesystem::path map, tickets;
    unsigned seed = 1;
    Point3 entrance{.85f,1.9f,4.8f};
    Point3 counter{.18f,1.9f,4.7f};
    Point3 driver{-.55f,1.9f,4.4f};
    Point3 exit{.85f,1.9f,-.45f};
};

struct SceneConfig {
    std::filesystem::path trailer;    // optional coupled section, own [sound]
    std::filesystem::path traffic_bus; // optional representative [sound_ai]
    bool cars = false;                // installed general AI car sound graph
    std::vector<std::filesystem::path> additional_trailers{};
};

struct Mobile {
    std::uint32_t id{};
    bool bus = false;
    Mat4 transform{};
    float speed = 0;   // m/s
    float doors = 0;   // [0,1]
    bool braking = false;
    std::uint16_t profile=0; // zero uses the default road graph, silent on rail
    bool rail=false, left=false; // platform side in the car's local frame
    float horn_distance=-1;  // metres of clearance, negative disables a warning
    bool priority_warning=false; // TrafficPriorityWarningNeeded for emergency scripts
    int blinker=0;            // native road lane 1 left, 2 right
};

struct Walker {
    std::uint64_t id{};
    Point3 feet{};        // world position in metres
    float cycle=-1;       // [0,1) stride phase or negative for distance tracking
};

struct Emitter {
    std::uint64_t id{};       // stable identity of this placement
    Mat4 transform{};         // object local to world
    std::uint16_t profile=0;  // ambience() result for a .sco definition
    int signal=-1;            // current signal aspect, negative when absent
    bool in_use=false;        // current occupancy from Environment::in_use
    float night=-1;           // current night factor, negative for solar fallback
};

inline constexpr float mobile_audible_distance = 65.f;

// Sound-only scripts use native 20 ms time quanta. Near sources keep their
// original rate; distant ones can integrate several quanta in one call.
struct ScriptCadence {
    unsigned far_interval=1;
    float near_distance=20;
    unsigned interval(float distance) const {
        return near_distance > 0 && distance <= near_distance ? 1u : std::clamp(far_interval,1u,5u);
    }
};

struct Scene {
    Mat4 vehicle{}, trailer{};     // world transforms of both sections
    Point3 right{1,0,0};           // camera right axis in world space
    std::span<const Mobile> traffic{};
    std::span<const Mat4> additional_trailers{};
    std::span<const Walker> walkers{};
    std::span<const Emitter> emitters{};
    float listener_height=-1; // metres above surface, negative for unknown
    ScriptCadence traffic_scripts{}, scenery_scripts{};
    bool doppler=true;
};

struct Stats {
    std::size_t nodes = 0;    // definitions in the sound graph
    std::size_t loaded = 0;   // unique decoded WAVs (including announcements)
    std::size_t missing = 0;  // missing, invalid or over-budget sources
    std::size_t active = 0;   // audible voices during the last mix
    std::size_t events = 0;   // incoming sound and soundfile notifications
    std::size_t dropped = 0;  // unmatched or unavailable notifications
    std::size_t spoken = 0, speech_missing = 0, speech_dropped = 0;
    std::size_t trailer_nodes = 0, traffic_nodes = 0, nearby = 0;
    std::size_t footsteps = 0, steps_dropped = 0;
    std::size_t announcements = 0, announcement_fallbacks = 0;
    std::size_t bytes = 0;    // decoded sample storage
    std::uint64_t frames = 0; // mixed stereo sample frames
    std::size_t profiles=0, profile_errors=0, rail_nearby=0;
    std::size_t profiles_prefetched=0;
    std::size_t scripted_nearby=0, traffic_script_errors=0, traffic_active=0;
    std::size_t walkers_nearby=0, outdoor_steps=0;
    std::size_t ambient_profiles=0, ambient_errors=0, ambient_skipped=0;
    std::size_t ambient_nearby=0, ambient_scripted=0, ambient_script_errors=0;
    std::size_t ambient_events=0, ambient_active=0;
    std::size_t ambient_replacements=0;  // installed-only, structurally matched graphs
    std::size_t traffic_horns=0; // authorized ev_AI_Horn bindings
    std::uint64_t traffic_script_calls=0, ambient_script_calls=0;
};

// Single-threaded mixer, suitable for offline tests and alternate device APIs.
// render() fills interleaved left/right 32-bit floats at sample_rate.
class Mixer {
public:
    static constexpr int sample_rate = 48000;
    Mixer(const Content& content, const std::filesystem::path& bus);
    ~Mixer();
    Mixer(const Mixer&) = delete;
    Mixer& operator=(const Mixer&) = delete;

    void configure(const SceneConfig&);
    // Nonblocking hint. True once a result is cached or ready for profile().
    bool prefetch_profile(const std::filesystem::path&,ScriptPolicy=ScriptPolicy::Installed);
    std::uint16_t profile(const std::filesystem::path& vehicle,ScriptPolicy=ScriptPolicy::Installed);
    std::uint16_t ambience(const std::filesystem::path& object,ScriptPolicy=ScriptPolicy::Installed);
    int ambience_mode(std::uint16_t profile) const;
    void speech(const SpeechConfig&);
    void event(std::string_view kind, std::string_view name);
    void update(const Machine& vm, Point3 listener, bool cab, float volume, bool paused, const Scene& = {});
    void render(std::span<float> stereo) noexcept;
    const Stats& stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Main-thread event and state updates with SDL3 delivering mixed samples.
class Player {
public:
    Player(const Content& content, const std::filesystem::path& bus);
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    void configure(const SceneConfig&);
    void prefetch_profile(const std::filesystem::path&,ScriptPolicy=ScriptPolicy::Installed);
    std::uint16_t profile(const std::filesystem::path& vehicle,ScriptPolicy=ScriptPolicy::Installed);
    std::uint16_t ambience(const std::filesystem::path& object,ScriptPolicy=ScriptPolicy::Installed);
    int ambience_mode(std::uint16_t profile) const;
    void speech(const SpeechConfig&);
    void event(std::string_view kind, std::string_view name);
    void update(const Machine& vm, Point3 listener, bool cab, float volume, bool paused, const Scene& = {});
    const Stats& stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace openbus::audio
