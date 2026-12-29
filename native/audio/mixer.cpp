#include "ambient.hpp"
#include "graph.hpp"
#include "platform/platform.hpp"
#include "platform/trace_detail.hpp"
#include "speech.hpp"
#include "traffic_audio.hpp"
#include "vehicle/announcement.hpp"

#include <SDL3/SDL_audio.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstring>
#include <sstream>
#include <type_traits>
#include <unordered_set>

namespace openbus::audio {
namespace {

namespace fs = std::filesystem;
using detail::Node;
constexpr std::size_t cache_limit = 512 * 1024 * 1024;
constexpr std::size_t file_limit = 64 * 1024 * 1024;

float safe(float x) { return std::isfinite(x) ? x : 0; }
float gain(float x) { return std::clamp(safe(x), 0.0f, 1.0f); }

// Installed packs use Step_*, HHStep_*, London Step-* and
// manufacturer-specific prefixes before the same Step_ suffix.
bool step_filename(std::string_view name) {
  return (name.find("step_") != name.npos || name.find("step-") != name.npos) &&
         name.ends_with(".wav") &&
         name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-. ") ==
             name.npos;
}

float local(const Numbers &numbers, const std::string &name) {
  const auto it = numbers.find(name);
  return it == numbers.end() ? 0 : safe(it->second);
}

struct Clip {
  // The installed packs mostly use mono or stereo 16-bit samples.
  // Keep their native precision until the mix without an expanded copy.
  std::vector<std::int16_t> pcm;
  std::vector<float> data;
  int rate = 0;
  bool mono = false;
  std::size_t frames() const {
    return pcm.empty() ? data.size() / 2 : mono ? pcm.size() : pcm.size() / 2;
  }
  std::size_t bytes() const {
    return data.size() * sizeof(float) + pcm.size() * sizeof(std::int16_t);
  }
};

std::unique_ptr<Clip> decode(const fs::path &file, std::size_t remaining) {
  std::error_code ec;
  if (fs::file_size(file, ec) > file_limit || ec)
    return {};
  SDL_AudioSpec source{};
  Uint8 *input = nullptr;
  Uint32 bytes = 0;
  if (!SDL_LoadWAV(platform::utf8(file).c_str(), &source, &input, &bytes))
    return {};
  std::unique_ptr<Uint8, decltype(&SDL_free)> owned_input(input, SDL_free);
  if (!bytes || bytes > file_limit || source.freq < 100 ||
      source.freq > 384000 || source.channels <= 0 || source.channels > 8)
    return {};
  const auto stride = SDL_AUDIO_BYTESIZE(source.format) *
                      static_cast<unsigned>(source.channels);
  if (!stride || bytes % stride)
    return {};
  if (source.format == SDL_AUDIO_S16 && source.channels <= 2) {
    if (bytes > remaining)
      return {};
    auto result = std::make_unique<Clip>();
    result->rate = source.freq;
    result->mono = source.channels == 1;
    result->pcm.resize(bytes / sizeof(std::int16_t));
    std::memcpy(result->pcm.data(), input, bytes);
    return result;
  }
  if (bytes / stride > remaining / (2 * sizeof(float)))
    return {};
  SDL_AudioSpec stereo{SDL_AUDIO_F32, 2, source.freq};
  Uint8 *converted = nullptr;
  int length = 0;
  if (!SDL_ConvertAudioSamples(&source, input, static_cast<int>(bytes), &stereo,
                               &converted, &length))
    return {};
  std::unique_ptr<Uint8, decltype(&SDL_free)> owned_output(converted, SDL_free);
  if (length <= 0 || static_cast<std::size_t>(length) > remaining || length % 8)
    return {};
  auto result = std::make_unique<Clip>();
  result->rate = source.freq;
  result->data.resize(static_cast<std::size_t>(length) / sizeof(float));
  std::memcpy(result->data.data(), converted, static_cast<std::size_t>(length));
  for (auto &v : result->data)
    v = std::clamp(safe(v), -1.0f, 1.0f);
  return result;
}

// This state belongs to the application thread. The audio callback neither
// opens files nor traverses game data, VM storage or this cache.
struct Binding {
  const Clip *source = nullptr;
  const Clip *pending = nullptr;
  bool previous_gate = false;
  bool selected = true;
  double opened = 0;
};

// One independently pitched voice per sound definition. Clips live in a
// stable cache until the stream has been closed. The callback can render
// any block size without allocating or retaining an output pointer.
struct Voice {
  const Clip *clip = nullptr;
  double position = 0, rate = 1, target_rate = 1;
  float left = 0, right = 0, target_left = 0, target_right = 0;
  bool loop = false;

  void restart(const Clip *source, bool repeating) {
    clip = source;
    position = 0;
    rate = target_rate;
    left = right = 0;
    loop = repeating;
  }

  bool mix(std::span<float> out) noexcept {
    if (!clip)
      return false;
    const auto count = clip->frames();
    const auto length = static_cast<double>(count);
    if (left + right + target_left + target_right < 1e-5f) {
      left = right = 0;
      if (!loop) {
        position += rate * static_cast<double>(out.size() / 2);
        if (position >= length)
          clip = nullptr;
      }
      return false;
    }
    if (clip->pcm.empty())
      mix_frames<2>(out, count, clip->data.data());
    else if (clip->mono)
      mix_frames<1>(out, count, clip->pcm.data());
    else
      mix_frames<2>(out, count, clip->pcm.data());
    return true;
  }

  // Dispatch once per voice, keeping the hot loop free of format tests.
  template <std::size_t channels, class Sample>
  void mix_frames(std::span<float> out, std::size_t count,
                  const Sample *pcm) noexcept {
    const auto length = static_cast<double>(count);
    const auto sample = [&](std::size_t at) OPENBUS_TRACE_LEAF {
      if constexpr (std::is_same_v<Sample, std::int16_t>)
        return static_cast<float>(pcm[at]) / 32768;
      else
        return pcm[at];
    };
    // Keep the recurrent voice state local to the loop so output buffer
    // stores cannot force the compiler to reload it through this pointer.
    auto cursor = position;
    auto pitch = rate;
    auto gain_l = left, gain_r = right;
    const auto desired_pitch = target_rate;
    const auto desired_l = target_left, desired_r = target_right;
    const bool repeating = loop;
    for (std::size_t i = 0; i + 1 < out.size(); i += 2) {
      const auto a = static_cast<std::size_t>(cursor);
      const auto b = a + 1 < count ? a + 1 : repeating ? 0 : a;
      const float f = static_cast<float>(cursor - static_cast<double>(a));
      gain_l += (desired_l - gain_l) * 0.008f;
      gain_r += (desired_r - gain_r) * 0.008f;
      pitch += (desired_pitch - pitch) * 0.004;
      const auto interpolate_channel =
          [&](std::size_t channel) OPENBUS_TRACE_LEAF {
            const auto begin = sample(channels * a + channel);
            return begin + f * (sample(channels * b + channel) - begin);
          };
      const auto first = interpolate_channel(0);
      out[i] += gain_l * first;
      out[i + 1] += gain_r * (channels == 1 ? first : interpolate_channel(1));
      cursor += pitch;
      if (cursor >= length) {
        if (!repeating) {
          clip = nullptr;
          break;
        }
        cursor = std::fmod(cursor, length);
      }
    }
    position = cursor;
    rate = pitch;
    left = gain_l;
    right = gain_r;
  }
};

// Linear response up to 0.8 with a smooth knee tending toward full scale.
float limit(float value) {
  const float magnitude = std::abs(value);
  if (magnitude <= 0.8f)
    return value;
  return std::copysign(1 - 0.2f / (1 + 5 * (magnitude - 0.8f)), value);
}

struct Bank {
  detail::Graph graph;
  std::vector<Binding> defaults;
};

// TSound's [onlyone] registry is keyed by the file. Canonical files share
// one Clip address, so the scene can arbitrate without filename lookups.
struct Exclusive {
  std::array<const Clip *, detail::ambient_limit * 64> claimed{};
  std::size_t size = 0;
  bool accept(const Clip *source) {
    for (std::size_t i = 0; i < size; ++i)
      if (claimed[i] == source)
        return false;
    if (size == claimed.size())
      return false;
    claimed[size++] = source;
    return true;
  }
};

struct Channel {
  const Bank *bank = nullptr;
  std::vector<Binding> bindings;
  std::vector<Voice> voices;
  std::optional<Text> number;

  void reserve(std::size_t limit) {
    bindings.reserve(limit);
    voices.reserve(limit);
  }
  void attach(const Bank &source) {
    bank = &source;
    bindings = source.defaults;
    voices.assign(bindings.size(), Voice{});
    number.reset();
  }
  void select(std::u16string_view id) {
    if (number && *number == id)
      return;
    number = id;
    Machine random;
    for (std::size_t i = 0; i < bindings.size(); ++i) {
      if (const auto choice = bank->graph.nodes[i].choice) {
        float value = 0;
        try {
          value = random.vehicle_random(id, choice->selector);
        } catch (const std::runtime_error &) {
          value = random.vehicle_random({}, choice->selector);
        }
        bindings[i].selected = value >= choice->low && value < choice->high;
      }
    }
  }

  bool accepts(std::string_view id) const {
    return bank && std::ranges::any_of(bank->graph.nodes, [&](const auto &n) {
             return std::ranges::find(n.triggers, id) != n.triggers.end();
           });
  }
  bool trigger(std::string_view id, const Clip *dynamic = nullptr,
               bool file = false) {
    if (!bank)
      return false;
    bool found = false;
    for (std::size_t i = 0; i < bindings.size(); ++i) {
      const auto &node = bank->graph.nodes[i];
      if (std::find(node.triggers.begin(), node.triggers.end(), id) ==
          node.triggers.end())
        continue;
      auto &binding = bindings[i];
      const auto *clip = file ? dynamic : binding.source;
      if (!clip)
        continue;
      binding.pending = clip;
      found = true;
    }
    return found;
  }
  void silence() {
    for (auto &voice : voices)
      voice.target_left = voice.target_right = 0;
  }
  std::size_t mix(std::span<float> out) noexcept {
    std::size_t mixed = 0;
    for (auto &voice : voices)
      mixed += voice.mix(out);
    return mixed;
  }
  void update(const Numbers &vars, double now, const Mat4 &pose,
              Point3 listener, Point3 right, bool cab, float outside,
              float level = 1, bool mobile = false, float doppler = 1,
              Exclusive *registry = nullptr) {
    const auto &graph = bank->graph;
    for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
      const Node &node = graph.nodes[i];
      auto &binding = bindings[i];
      auto &voice = voices[i];
      const bool triggered = !node.triggers.empty();
      const bool gate =
          binding.selected &&
          (triggered ||
           std::all_of(node.conditions.begin(), node.conditions.end(),
                       [&](const auto &condition) {
                         return condition.accepts(
                             local(vars, condition.variable));
                       }));
      const bool begin = gate && (triggered ? binding.pending != nullptr
                                            : !binding.previous_gate);
      binding.previous_gate = gate;
      const Clip *clip =
          triggered ? (begin ? binding.pending : voice.clip) : binding.source;
      binding.pending = nullptr;
      if (!clip)
        continue;
      if (begin)
        binding.opened = now;
      const auto elapsed =
          static_cast<float>(std::max(0.0, now - binding.opened));
      const auto delta = pose.point(node.position) - listener;
      const float distance = length(delta);
      const float cosine =
          dot(node.direction, node.direction) > 0
              ? -dot(pose.vector(node.direction), normalized(delta))
              : 1;
      float amplitude = gate ? node.gain * level : 0;
      if (node.viewpoint && !(node.viewpoint & (cab ? 2u : 1u)))
        amplitude *= cab ? outside : 0;
      for (const auto &[variable, curve] : node.gains) {
        const float value = variable == "-1"   ? elapsed
                            : variable == "-2" ? cosine
                                               : local(vars, variable);
        if (!curve.empty())
          amplitude *= interpolate(curve, value);
      }
      const float hz =
          node.pitch.empty()
              ? static_cast<float>(clip->rate)
              : safe(node.sample_rate * std::abs(local(vars, node.pitch)) /
                     node.reference);
      if (hz < 100)
        amplitude = 0;
      voice.target_rate =
          std::clamp(hz * doppler, 100.0f, 384000.0f) / Mixer::sample_rate;
      float pan = 0;
      if ((node.radius >= 0 || mobile) && distance > 0) {
        const auto radius = node.radius >= 0 ? node.radius : 3.0f;
        amplitude *= std::min(1.0f, radius / distance);
        pan = std::clamp(safe(dot(delta, right) / std::max(distance, 1.0f)),
                         -1.0f, 1.0f);
      }
      amplitude = std::clamp(safe(amplitude), 0.0f, 4.0f);
      if (node.exclusive && registry && amplitude > 0 &&
          !registry->accept(clip))
        amplitude = 0;
      voice.target_left = amplitude * std::sqrt(1 - pan);
      voice.target_right = amplitude * std::sqrt(1 + pan);
      if (begin)
        voice.restart(clip, node.loop && !triggered);
    }
  }
};

struct TrafficChannel {
  detail::MobileState state;
  Channel player;
  bool used = false;
};

struct Profile {
  std::shared_ptr<const Bank> bank;
  std::unique_ptr<detail::MobileProgram> controller;
  float standard_brake = 1.6f;
};

struct AmbientProfile {
  std::unique_ptr<Bank> bank;
  std::unique_ptr<Program> script;
  float range = 40;
  int mode = 0;
};

struct AmbientChannel {
  detail::AmbientState state;
  Channel player;
  bool used = false;
};

// Built off the device thread. The next synchronized update publishes all
// channels together, keeping every bank at a stable address while playing.
struct Environment {
  struct Footfall {
    Channel sound;
    Point3 origin{};
  };
  Bank cars, buses;
  Bank steps;
  detail::Gait gait;
  std::array<Footfall, 8> pavement;
  std::size_t next_foot = 0;
  std::vector<Bank> trailers;
  std::vector<Channel> tails;
  std::array<TrafficChannel, detail::mobile_limit> channels;
  std::array<AmbientChannel, detail::ambient_limit> scenery;
  Voice rain;

  void ambience(const Scene &scene, const Machine &host, Point3 listener,
                Point3 right, bool cab, double now, float outside,
                std::span<const AmbientProfile> profiles, Stats &stats) {
    constexpr auto limit = detail::ambient_limit;
    std::array<const Emitter *, limit> selected{};
    std::array<float, limit> distance{};
    std::size_t count = 0;
    for (const auto &object : scene.emitters) {
      if (!object.profile || object.profile > profiles.size())
        continue;
      const auto d = length(object.transform.point({}) - listener);
      if (!(d < profiles[object.profile - 1].range) ||
          (count == limit && d >= distance.back()))
        continue;
      auto index = std::min(count, limit - 1);
      while (index && d < distance[index - 1]) {
        distance[index] = distance[index - 1];
        selected[index] = selected[index - 1];
        --index;
      }
      distance[index] = d;
      selected[index] = &object;
      count = std::min(count + 1, limit);
    }
    stats.ambient_nearby = count;
    stats.ambient_scripted = 0;
    std::array<AmbientChannel *, limit> slots{};
    Exclusive exclusive;
    for (auto &channel : scenery)
      channel.used = false;
    for (std::size_t i = 0; i < count; ++i)
      for (auto &channel : scenery)
        if (!channel.used && channel.state.matches(*selected[i]) &&
            channel.state.continuous(host, now)) {
          slots[i] = &channel;
          channel.used = true;
          break;
        }
    for (std::size_t i = 0; i < count; ++i) {
      const auto &object = *selected[i];
      const auto &profile = profiles[object.profile - 1];
      if (!slots[i]) {
        auto &channel = *std::ranges::find_if(
            scenery, [](const auto &item) { return !item.used; });
        slots[i] = &channel;
        channel.used = true;
        channel.player.attach(*profile.bank);
        channel.player.select(
            detail::variation_number(static_cast<std::uint32_t>(object.id)));
        channel.state.assign(object);
      }
      auto &channel = *slots[i];
      const bool failed = channel.state.failed;
      const bool scripted = channel.state.run(
          object, profile.script.get(), host, now,
          scene.scenery_scripts.interval(distance[i]),
          stats.ambient_script_calls,
          [&](std::string_view kind, std::string_view name) {
            if (kind == "sound" && channel.player.trigger(key(name)))
              ++stats.ambient_events;
          });
      if (scripted)
        ++stats.ambient_scripted;
      if (!failed && channel.state.failed)
        ++stats.ambient_script_errors;
      const auto fade =
          gain((profile.range - distance[i]) / (.2f * profile.range));
      const float level = .4f * fade * (cab ? .12f + .55f * outside : 1);
      channel.player.update(channel.state.vm.locals, now, object.transform,
                            listener, right, false, 0, level, true, 1,
                            &exclusive);
    }
    for (auto &channel : scenery)
      if (!channel.used && channel.state.active) {
        channel.state.active = false;
        channel.player.silence();
      }
  }

  void pedestrians(const Scene &scene, Point3 listener, Point3 right, bool cab,
                   double now, float outside, Stats &stats) {
    if (steps.defaults.empty())
      return;
    std::array<Point3, 8> hits{};
    const auto count = gait.contacts(scene.walkers, listener, now, hits);
    stats.walkers_nearby = gait.count;
    for (std::size_t i = 0; i < count; ++i) {
      auto &foot = pavement[next_foot];
      next_foot = (next_foot + 1) % pavement.size();
      foot.origin = hits[i];
      if (foot.sound.trigger("step"))
        ++stats.outdoor_steps;
    }
    for (auto &foot : pavement) {
      const auto distance = length(foot.origin - listener);
      const float level =
          (cab ? .04f + .18f * outside : .34f) * gain((14 - distance) / 4);
      foot.sound.update({}, now, Mat4::translation(foot.origin), listener,
                        right, false, 0, level, true);
    }
  }

  std::size_t traffic(const Scene &scene, Point3 listener, Point3 right,
                      bool cab, double now, float street, float outside,
                      const Numbers &system, std::span<const Profile> profiles,
                      Stats &stats) {
    const auto nearby =
        detail::nearest(scene.traffic, listener, !cars.defaults.empty(),
                        !buses.defaults.empty(), profiles.size());
    stats.rail_nearby = stats.scripted_nearby = 0;
    std::array<TrafficChannel *, detail::mobile_limit> slots{};
    for (auto &c : channels)
      c.used = false;
    std::size_t count = 0;
    // Match retained IDs first so a newcomer cannot steal an active
    // loop from a vehicle that only moved down the distance ranking.
    while (count < nearby.size() && nearby[count]) {
      for (auto &c : channels)
        if (!c.used && c.state.matches(*nearby[count])) {
          slots[count] = &c;
          c.used = true;
          break;
        }
      ++count;
    }
    for (std::size_t i = 0; i < count; ++i) {
      const auto &a = *nearby[i];
      const Profile *model = a.profile && a.profile <= profiles.size()
                                 ? &profiles[a.profile - 1]
                                 : nullptr;
      if (a.rail)
        ++stats.rail_nearby;
      if (!slots[i]) {
        auto &c = *std::find_if(channels.begin(), channels.end(),
                                [](const auto &t) { return !t.used; });
        c.used = true;
        c.player.attach(model ? *model->bank : a.bus ? buses : cars);
        c.player.select(detail::variation_number(a.id));
        slots[i] = &c;
      }
      auto &c = *slots[i];
      using Edge = detail::MobileState::Edge;
      const auto prior_priority =
          c.state.variables.find("trafficprioritywarningneeded");
      const bool priority_changed =
          c.state.matches(a) && prior_priority != c.state.variables.end() &&
          (prior_priority->second > .5f) != a.priority_warning;
      const auto edge = c.state.update(a, now, street, listener);
      const auto d = length(a.transform.point({}) - listener);
      if (c.state.warn(a, model ? model->standard_brake : 1.6f) &&
          c.player.trigger("ev_ai_horn"))
        ++stats.traffic_horns;
      const Numbers *variables = &c.state.variables;
      bool scripted = false;
      if (model && model->controller && !c.state.failed) {
        scripted =
            c.state.run(*model->controller, system,
                        edge != Edge::None || priority_changed
                            ? 1u
                            : scene.traffic_scripts.interval(d),
                        stats.traffic_script_calls,
                        [&](std::string_view kind, std::string_view name) {
                          if (kind == "sound")
                            c.player.trigger(key(name));
                        });
        if (scripted) {
          ++stats.scripted_nearby;
          variables = &c.state.vm->locals;
        } else
          ++stats.traffic_script_errors;
      }
      if (edge != Edge::None && a.rail && !scripted) {
        const std::string side = a.left ? "l" : "r";
        if (edge == Edge::Close)
          c.player.trigger("ev_tuerenschliessen_" + side);
        if (edge == Edge::Shut)
          for (int j = 1; j <= 4; ++j)
            c.player.trigger("ev_doorhitclose_" + std::to_string(j) + side);
      } else if (edge != Edge::None && !a.rail) {
        const auto cue = edge == Edge::Open    ? "ev_doortriggeropen_"
                         : edge == Edge::Close ? "ev_doortriggerclose_"
                                               : "ev_doorhitclose_";
        for (int j = 0; j < 3; ++j)
          c.player.trigger(cue + std::to_string(j));
      }
      const float fade = gain((mobile_audible_distance - d) / 15);
      const float level = (a.rail  ? .38f
                           : a.bus ? .48f
                                   : .35f) *
                          (cab ? .12f + .55f * outside : 1) * fade;
      c.player.update(*variables, now, a.transform, listener, right, false, 0,
                      level, true, c.state.doppler);
    }
    for (auto &c : channels)
      if (!c.used && c.state.assigned) {
        c.state.assigned = false;
        c.player.silence();
      }
    return count;
  }
  std::size_t mix(std::span<float> out, std::size_t &traffic_active,
                  std::size_t &ambient_active) noexcept {
    std::size_t n = rain.mix(out);
    for (auto &foot : pavement)
      n += foot.sound.mix(out);
    for (auto &tail : tails)
      n += tail.mix(out);
    for (auto &c : channels)
      traffic_active += c.player.mix(out);
    for (auto &c : scenery)
      ambient_active += c.player.mix(out);
    return n + traffic_active + ambient_active;
  }
};
} // namespace

struct Mixer::Impl {
  struct Line {
    const Clip *clip;
    Point3 origin;
    bool request;
    std::size_t section;
  };
  struct Speaker {
    Voice voice;
    Point3 origin{};
    std::size_t section = 0;
    std::vector<Line> waiting;
  };
  struct Step {
    const Clip *clip = nullptr;
    Point3 origin{};
    std::size_t section = 0;
  };
  struct Foot {
    Voice voice;
    Step step;
  };
  struct Announcement {
    const Clip *clip = nullptr;
    std::string_view id{};
    float requested = 0;
  };
  Content content;
  Bank bus;
  Channel head;
  std::unique_ptr<Environment> environment, pending;
  std::unordered_map<fs::path, std::unique_ptr<Clip>> clips;
  std::unordered_set<std::string> missing;
  std::vector<Profile> profiles;
  std::vector<AmbientProfile> ambient_profiles;
  std::array<std::unordered_map<fs::path, std::uint16_t>, 2> ambient_cache;
  std::array<std::unordered_map<fs::path, std::uint16_t>, 2> model_cache;
  std::unordered_map<fs::path, std::shared_ptr<const Bank>> graph_cache;
  std::optional<detail::Speech> speech;
  std::array<Speaker, 2> speakers; // separate passenger and driver queues
  std::array<Step, 8> next_steps{};
  std::array<Foot, 8> feet{};
  std::size_t step_count = 0, next_foot = 0;
  Announcement next_stop;
  std::string last_announcement;
  double last_call = 0, last_update = 0;
  mutable Stats stats;
  std::atomic<std::size_t> active{0};
  std::atomic<std::size_t> active_traffic{0};
  std::atomic<std::size_t> active_ambient{0};
  std::atomic<std::uint64_t> frames{0};
  float master = 0;
  bool paused = true;

  Impl(const Content &c, const fs::path &file) : content(c) {
    prepare(bus, detail::Graph::load(c, file));
    head.attach(bus);
    stats.nodes = bus.graph.nodes.size();
  }

  void prepare(Bank &bank, detail::Graph graph) {
    bank.graph = std::move(graph);
    bank.defaults.resize(bank.graph.nodes.size());
    for (std::size_t i = 0; i < bank.defaults.size(); ++i) {
      const auto &name = bank.graph.nodes[i].file;
      if (!name.empty())
        bank.defaults[i].source = load(bank.graph.folder, name);
    }
  }

  std::uint16_t profile(const fs::path &file, ScriptPolicy policy) {
    if (file.empty())
      return 0;
    auto &cache = model_cache[policy == ScriptPolicy::Strict ? 0 : 1];
    if (const auto it = cache.find(file); it != cache.end())
      return it->second;
    if (cache.size() >= 1024)
      return 0;
    auto &id = cache[file];
    try {
      const auto extension = key(file.extension().string());
      if (extension != ".ovh" && extension != ".bus")
        throw std::runtime_error("unknown AI model");
      const auto path = content.require(file);
      if (path != file)
        return id = profile(path, policy);
      if (profiles.size() >= 128)
        throw std::runtime_error("traffic graph limit");
      const auto source =
          detail::Graph::source(content, path, extension == ".bus",
                                policy == ScriptPolicy::Installed);
      auto &bank = graph_cache[source];
      if (!bank) {
        auto graph = detail::Graph::read(content, source);
        if (graph.nodes.empty() || graph.nodes.size() > 256)
          throw std::runtime_error("invalid traffic graph size");
        auto loaded = std::make_shared<Bank>();
        prepare(*loaded, std::move(graph));
        if (std::ranges::none_of(loaded->defaults, [](const auto &binding) {
              return binding.source;
            }))
          throw std::runtime_error("no playable traffic effects");
        bank = std::move(loaded);
      }
      Profile model{bank, {}};
      if (extension == ".ovh" &&
          path.parent_path().parent_path() == content.find("Vehicles"))
        try {
          const auto definition = key(read_text(path));
          std::istringstream lines(definition);
          for (std::string line; std::getline(lines, line);) {
            line.erase(line.find_last_not_of(" \t\r") + 1);
            if (line != "[ai_brakeperformance]" || !std::getline(lines, line))
              continue;
            std::replace(line.begin(), line.end(), ',', '.');
            float brake = 0;
            if (std::istringstream(line) >> brake && std::isfinite(brake) &&
                brake > 0)
              model.standard_brake = brake;
          }
          if (definition.find("[script]") != std::string::npos) {
            auto program = Program::vehicle(path, {}, policy);
            if (program.blocks.contains("frame_ai") ||
                program.blocks.contains("frame"))
              model.controller =
                  std::make_unique<detail::MobileProgram>(std::move(program));
          }
        } catch (const std::runtime_error &) {
          ++stats.traffic_script_errors;
        }
      profiles.push_back(std::move(model));
      stats.profiles = profiles.size();
      id = static_cast<std::uint16_t>(profiles.size());
    } catch (const std::runtime_error &) {
      ++stats.profile_errors;
    }
    return id;
  }

  std::uint16_t ambience(const fs::path &file, ScriptPolicy policy) {
    if (file.empty())
      return 0;
    auto &cache = ambient_cache[policy == ScriptPolicy::Strict ? 0 : 1];
    if (const auto it = cache.find(file); it != cache.end())
      return it->second;
    if (cache.size() >= 1024)
      return 0;
    auto &id = cache[file];
    try {
      const auto path = content.require(file);
      if (path != file)
        return id = ambience(path, policy);
      const auto root = content.require("Sceneryobjects");
      const auto local = path.lexically_relative(root);
      if (local.empty() || *local.begin() == ".." ||
          key(path.extension().string()) != ".sco" ||
          ambient_profiles.size() >= 128)
        throw std::runtime_error("invalid sound object");
      fs::path source, controller = path;
      bool replacement = false;
      try {
        source = detail::Graph::source(content, path, false);
      } catch (const std::runtime_error &) {
        if (policy != ScriptPolicy::Installed)
          throw;
        const auto other = detail::alternate_scenery(content, root, path);
        if (other.graph_owner.empty())
          throw;
        source = detail::Graph::source(content, other.graph_owner, false);
        controller = other.controller;
        replacement = true;
      }
      if (detail::excluded_sound(source.filename().string()) ||
          key(source.extension().string()) != ".cfg") {
        ++stats.ambient_skipped;
        return 0;
      }
      auto graph = detail::Graph::read(content, source);
      if (graph.nodes.size() > 64)
        throw std::runtime_error("ambient graph too large");
      std::erase_if(graph.nodes, [&](const Node &node) {
        return node.file.empty() || detail::excluded_sound(node.file);
      });
      if (graph.nodes.empty()) {
        ++stats.ambient_skipped;
        return 0;
      }
      AmbientProfile model;
      model.bank = std::make_unique<Bank>();
      for (const auto &node : graph.nodes)
        model.range =
            std::max(model.range,
                     std::min(360.f, length(node.position) + 10 * node.radius));
      prepare(*model.bank, std::move(graph));
      if (std::ranges::none_of(model.bank->defaults,
                               [](const auto &b) { return b.source; }))
        throw std::runtime_error("no playable ambient effect");
      std::istringstream rows(read_text(path));
      bool script = false;
      for (std::string row; std::getline(rows, row);) {
        row.erase(row.find_last_not_of(" \t\r") + 1);
        const auto tag = key(row);
        if (tag == "[script]")
          script = true;
        if (tag == "[nightmapmode]" && std::getline(rows, row)) {
          int mode = 0;
          if (std::istringstream(row) >> mode && mode >= 0 && mode <= 4)
            model.mode = mode;
        }
      }
      if (script)
        try {
          auto program = Program::vehicle(controller, {}, policy);
          if (program.blocks.contains("frame") ||
              program.blocks.contains("init"))
            model.script = std::make_unique<Program>(std::move(program));
        } catch (const std::runtime_error &) {
          ++stats.ambient_script_errors;
        }
      ambient_profiles.push_back(std::move(model));
      if (replacement)
        ++stats.ambient_replacements;
      stats.ambient_profiles = ambient_profiles.size();
      id = static_cast<std::uint16_t>(ambient_profiles.size());
    } catch (const std::runtime_error &) {
      ++stats.ambient_errors;
    }
    return id;
  }

  void configure(const SceneConfig &cfg) {
    auto next = std::make_unique<Environment>();
    // A missing optional component must leave the cab graph operational.
    const auto optional = [&](Bank &bank, auto read) {
      try {
        prepare(bank, read());
      } catch (const std::runtime_error &) {
        ++stats.missing;
      }
    };
    if (cfg.additional_trailers.size() > 30 ||
        (cfg.trailer.empty() && !cfg.additional_trailers.empty()))
      throw std::invalid_argument("unexpected additional trailer sound graphs");
    if (!cfg.trailer.empty()) {
      next->trailers.resize(1 + cfg.additional_trailers.size());
      next->tails.resize(next->trailers.size());
      for (std::size_t i = 0; i < next->tails.size(); ++i) {
        const auto &file = i ? cfg.additional_trailers[i - 1] : cfg.trailer;
        optional(next->trailers[i],
                 [&] { return detail::Graph::load(content, file); });
        next->tails[i].attach(next->trailers[i]);
      }
    }
    if (!cfg.traffic_bus.empty())
      optional(next->buses, [&] {
        return detail::Graph::load(content, cfg.traffic_bus, true);
      });
    if (cfg.cars)
      optional(next->cars, [&] {
        return detail::Graph::read(content, "Sounds/AI_Cars/sound.cfg");
      });
    if (const auto file = content.find("Sounds/Passengers/sound.cfg");
        !file.empty()) {
      optional(next->steps, [&] {
        auto graph = detail::Graph::read(content, file);
        const auto folder = content.find("Sounds/Passengers");
        std::erase_if(graph.nodes, [&](const Node &node) {
          return !std::ranges::contains(node.triggers,
                                        std::string_view{"step"}) ||
                 !step_filename(key(node.file)) ||
                 content.find(folder, node.file).parent_path() != folder;
        });
        if (graph.nodes.empty() || graph.nodes.size() > 8)
          throw std::runtime_error("invalid outdoor footsteps");
        return graph;
      });
      for (auto &foot : next->pavement)
        foot.sound.attach(next->steps);
    }
    const auto path = content.find("Sounds/rain_outside.wav");
    if (!path.empty())
      if (const auto *clip = load(content.root(), path.string())) {
        next->rain.target_rate =
            static_cast<float>(clip->rate) / Mixer::sample_rate;
        next->rain.restart(clip, true);
      }
    const auto count =
        std::max(next->cars.defaults.size(), next->buses.defaults.size());
    for (auto &c : next->channels)
      c.player.reserve(count);
    stats.trailer_nodes = 0;
    for (const auto &bank : next->trailers)
      stats.trailer_nodes += bank.defaults.size();
    stats.traffic_nodes =
        next->cars.defaults.size() + next->buses.defaults.size();
    stats.nearby = 0;
    stats.walkers_nearby = 0;
    next_stop = {};
    pending = std::move(next);
  }

  const Clip *load(const fs::path &folder, const std::string &name) {
    if (name.empty() || name.size() > 4096)
      return nullptr;
    const auto id = (folder / name).string();
    if (missing.contains(id))
      return nullptr;
    const auto filename = key(name);
    // This player is for local vehicle effects and speech. Do not start
    // a radio, playlist or an external content provider.
    if (!filename.ends_with(".wav") ||
        filename.find("radio") != std::string::npos ||
        filename.find("music") != std::string::npos ||
        filename.find("musik") != std::string::npos)
      return nullptr;
    const auto path = content.find(folder, name);
    if (!path.empty()) {
      if (const auto it = clips.find(path); it != clips.end())
        return it->second.get();
      if (clips.size() < 8192) {
        if (auto clip = decode(path, cache_limit - stats.bytes)) {
          stats.bytes += clip->bytes();
          ++stats.loaded;
          return clips.emplace(path, std::move(clip)).first->second.get();
        }
      }
    }
    if (missing.size() < 4096)
      missing.insert(id);
    ++stats.missing;
    return nullptr;
  }

  static bool location(std::string_view &event, Point3 &origin,
                       std::size_t &index) {
    const auto first = event.find(' ');
    if (event.size() > 256 || first == event.npos)
      return false;
    const auto section =
        std::from_chars(event.data(), event.data() + first, index);
    if (section.ec != std::errc{} || section.ptr != event.data() + first ||
        index > 31)
      return false;
    event.remove_prefix(first + 1);
    for (auto *axis : {&origin.x, &origin.y, &origin.z}) {
      const auto space = event.find(' ');
      if (space == std::string_view::npos)
        return false;
      const auto *end = event.data() + space;
      const auto [ptr, ec] = std::from_chars(event.data(), end, *axis);
      if (ec != std::errc{} || ptr != end || !std::isfinite(*axis) ||
          std::abs(*axis) > 100)
        return false;
      event.remove_prefix(space + 1);
    }
    return !event.empty();
  }

  bool queue_step(std::string_view event) {
    Step step;
    if (step_count == next_steps.size() ||
        !location(event, step.origin, step.section))
      return false;
    const auto name = key(event);
    if (!step_filename(name))
      return false;
    const auto folder = content.find("Sounds/Passengers");
    if (folder.empty())
      return false;
    const auto path = content.find(folder, name);
    if (path.empty() || path.parent_path() != folder)
      return false;
    step.clip = load(folder, name);
    if (!step.clip)
      return false;
    next_steps[step_count++] = step;
    return true;
  }

  template <class F> bool channels(F apply) {
    bool found = apply(head);
    if (auto *world = pending ? pending.get() : environment.get())
      for (auto &tail : world->tails)
        found = apply(tail) || found;
    return found;
  }

  // Scripts and the HOF provide identifiers, never arbitrary file paths.
  // Resolve a possible replacement on the event thread, outside the SDL
  // stream lock. It is published only if a scripted file does not play.
  Announcement announcement(std::string_view value) {
    const auto space = value.find(' ');
    if (space == value.npos || space > 160 || value.size() < space + 5 ||
        value[space + 2] != ' ' ||
        (value[space + 1] != '0' && value[space + 1] != '1'))
      return {};
    auto ids = value.substr(0, space);
    const bool terminal = value[space + 1] == '1';
    value.remove_prefix(space + 3);
    const auto field = value.find(' ');
    if (field == value.npos)
      return {};
    float requested = 0;
    const auto end = value.data() + field;
    const auto [ptr, ec] = std::from_chars(value.data(), end, requested);
    if (ec != std::errc{} || ptr != end || !std::isfinite(requested) ||
        requested < 0)
      return {};
    value.remove_prefix(field + 1);
    const auto tab = value.find('\t');
    if (tab == value.npos)
      return {};
    const auto subdir = value.substr(0, tab), stop = value.substr(tab + 1);
    const auto component = [](std::string_view s) {
      return !s.empty() && s.size() <= 255 && s != "." && s != ".." &&
             s.find_first_of("\\/:") == s.npos &&
             std::ranges::none_of(
                 s, [](unsigned char c) { return c < 32 || c == 127; });
    };
    if (!component(subdir) || !component(stop))
      return {};
    std::string_view speaker;
    while (!ids.empty()) {
      const auto comma = ids.find(',');
      const auto id = ids.substr(0, comma);
      const auto it = std::ranges::find(vehicle::stop_speakers, id);
      if (it == vehicle::stop_speakers.end())
        return {};
      if (speaker.empty() &&
          channels([&](Channel &c) { return c.accepts(id); }))
        speaker = *it;
      if (comma == ids.npos)
        break;
      ids.remove_prefix(comma + 1);
    }
    if (speaker.empty())
      return {};
    const auto root = content.find("Vehicles/Announcements");
    if (root.empty())
      return {};
    const auto folder = content.find(root, subdir);
    if (folder.empty() || folder.parent_path() != root)
      return {};
    const auto file = [&](const char *suffix) -> const Clip * {
      const auto name = std::string(stop) + suffix;
      const auto path = content.find(folder, name);
      if (path.empty() || path.parent_path() != folder)
        return nullptr;
      return load(folder, name);
    };
    const auto *clip = terminal ? file("_#terminus.wav") : nullptr;
    return {clip ? clip : file(".wav"), speaker, requested};
  }

  void event(std::string_view kind, std::string_view value) {
    if (kind == "announcement") {
      next_stop = announcement(value);
      return;
    }
    if (kind == "step") {
      if (!queue_step(value))
        ++stats.steps_dropped;
      return;
    }
    if (kind == "voice" || kind == "voice_at") {
      if (!speech)
        return;
      Point3 origin;
      std::size_t section = 0;
      if (kind == "voice_at" && !location(value, origin, section)) {
        ++stats.speech_missing;
        return;
      }
      const auto line = speech->find(value);
      if (!line) {
        if (!value.ends_with(" goodbye"))
          ++stats.speech_missing;
        return;
      }
      const auto *clip = load(content.root(), line->file.string());
      if (!clip) {
        ++stats.speech_missing;
        return;
      }
      const bool request = value.find(" ticket_") != std::string_view::npos;
      auto &queue = speakers[line->actor ? 0 : 1].waiting;
      if (queue.size() >= 4) {
        ++stats.speech_dropped;
        const auto old = std::find_if(queue.begin(), queue.end(),
                                      [](const Line &l) { return !l.request; });
        if (!request || old == queue.end())
          return;
        queue.erase(old);
      }
      queue.push_back({clip, kind == "voice_at" ? origin : line->position,
                       request, section});
      return;
    }
    if (kind != "sound" && kind != "soundfile")
      return;
    ++stats.events;
    const auto split =
        kind == "soundfile" ? value.find(' ') : std::string_view::npos;
    const auto name = key(value.substr(0, split));
    const bool pa = kind == "soundfile" &&
                    std::ranges::find(vehicle::stop_speakers, name) !=
                        vehicle::stop_speakers.end();
    // Some printers assert a file request on every 20 ms frame. Keep
    // playing the first copy until they release or change the request.
    if (pa && value == last_announcement && last_update >= last_call &&
        last_update - last_call < .25) {
      last_call = last_update;
      next_stop = {};
      return;
    }
    const bool found = channels([&](Channel &channel) {
      if (!channel.bank)
        return false;
      if (kind == "sound")
        return channel.trigger(name);
      if (split == std::string_view::npos || !channel.accepts(name))
        return false;
      const auto &graph = channel.bank->graph;
      return channel.trigger(
          name, load(graph.folder, std::string(value.substr(split + 1))), true);
    });
    if (pa && found) {
      ++stats.announcements;
      last_announcement = value;
      last_call = last_update;
      next_stop = {};
    }
    if (!found)
      ++stats.dropped;
  }

  // Update mixer targets from a simulation snapshot under the stream lock.
  // The callback consumes those targets independently, including silence
  // while paused. No spatial computation is needed for a paused scene.
  void update(const Machine &vm, Point3 local_listener, bool cab, float volume,
              bool pause, const Scene &scene) {
    if (pending)
      environment = std::move(pending);
    paused = pause;
    master = gain(volume);
    if (paused)
      return;
    const auto it = vm.string_vars.find("number");
    const auto number = it == vm.string_vars.end()
                            ? std::u16string_view{}
                            : std::u16string_view(it->second);
    const auto listener = scene.vehicle.point(local_listener);
    const auto right = normalized(scene.right, {1, 0, 0});
    const auto pose_for = [&](std::size_t section) -> const Mat4 & {
      if (section == 0)
        return scene.vehicle;
      if (section == 1 || section - 2 >= scene.additional_trailers.size())
        return scene.trailer;
      return scene.additional_trailers[section - 2];
    };
    const auto &vars = vm.locals;
    const auto clock = vm.system.find("gettime");
    const double now =
        clock != vm.system.end()
            ? safe(clock->second)
            : static_cast<double>(frames.load(std::memory_order_relaxed)) /
                  Mixer::sample_rate;
    last_update = now;
    // A stop can change after the current vehicle tick. Give the
    // printer's next frame a chance to issue its preferred recording.
    if (next_stop.clip &&
        (clock == vm.system.end() || now > next_stop.requested)) {
      if (channels([&](Channel &channel) {
            return channel.trigger(next_stop.id, next_stop.clip, true);
          })) {
        ++stats.announcements;
        ++stats.announcement_fallbacks;
      }
      next_stop = {};
    }
    const float outside = gain(local(vars, "snd_outsidevol"));
    for (std::size_t i = 0; i < step_count; ++i) {
      auto &foot = feet[next_foot];
      next_foot = (next_foot + 1) % feet.size();
      foot.step = next_steps[i];
      foot.voice.target_rate =
          static_cast<float>(foot.step.clip->rate) / Mixer::sample_rate;
      foot.voice.restart(foot.step.clip, false);
      ++stats.footsteps;
    }
    step_count = 0;
    for (auto &foot : feet)
      if (foot.voice.clip) {
        const auto &pose = pose_for(foot.step.section);
        const Point3 delta = pose.point(foot.step.origin) - listener;
        const auto distance = std::max(1.0f, length(delta));
        const auto pan =
            std::clamp(safe(dot(delta, right) / distance), -1.0f, 1.0f);
        const float volume_at_ear = (cab ? .26f : .11f) / distance;
        foot.voice.target_left = volume_at_ear * std::sqrt(1 - pan);
        foot.voice.target_right = volume_at_ear * std::sqrt(1 + pan);
      }
    for (auto &speaker : speakers) {
      auto &voice = speaker.voice;
      if (!voice.clip && !speaker.waiting.empty()) {
        const auto next = speaker.waiting.front();
        speaker.waiting.erase(speaker.waiting.begin());
        speaker.origin = next.origin;
        speaker.section = next.section;
        voice.target_rate =
            static_cast<float>(next.clip->rate) / Mixer::sample_rate;
        voice.restart(next.clip, false);
        ++stats.spoken;
      }
      if (!voice.clip)
        continue;
      const auto delta =
          pose_for(speaker.section).point(speaker.origin) - listener;
      const auto distance = std::max(1.0f, length(delta));
      const auto pan =
          std::clamp(safe(dot(delta, right) / distance), -1.0f, 1.0f);
      const auto amplitude =
          (cab ? .78f : .30f) * std::min(1.0f, 1.5f / distance);
      voice.target_left = amplitude * std::sqrt(1 - pan);
      voice.target_right = amplitude * std::sqrt(1 + pan);
    }
    head.select(number);
    head.update(vars, now, scene.vehicle, listener, right, cab, outside);
    if (environment) {
      auto &world = *environment;
      for (std::size_t i = 0; i < world.tails.size(); ++i) {
        world.tails[i].select(number);
        world.tails[i].update(vars, now, pose_for(i + 1), listener, right, cab,
                              outside);
      }
      stats.nearby = world.traffic(scene, listener, right, cab, now,
                                   local(vars, "streetcond"), outside,
                                   vm.system, profiles, stats);
      world.pedestrians(scene, listener, right, cab, now, outside, stats);
      world.ambience(scene, vm, listener, right, cab, now, outside,
                     ambient_profiles, stats);
      // Glass impingement changes with orientation and wind. The
      // outdoor rain bed follows the atmosphere instead.
      const auto rain = vm.system.find("weather_precipitation");
      const auto amount =
          rain == vm.system.end() ? local(vars, "preciprate") : rain->second;
      // TWeather.Calculate at 00756404 multiplies byte intensity
      // by 0.02 and divides by ear height above the local surface.
      float rainfall = local(vars, "preciptype") == 1 ? gain(amount) : 0;
      if (rainfall > 0 && scene.listener_height >= 0 &&
          std::isfinite(scene.listener_height))
        rainfall = scene.listener_height == 0
                       ? 1.f
                       : gain(5.1f * rainfall / scene.listener_height);
      world.rain.target_left = world.rain.target_right =
          rainfall * (cab ? .045f + .20f * outside : .35f);
    }
  }

  void render(std::span<float> out) noexcept {
    std::fill(out.begin(), out.end(), 0);
    std::size_t mixed = 0, traffic_active = 0, ambient_active = 0;
    if (!paused) {
      mixed += head.mix(out);
      if (environment)
        mixed += environment->mix(out, traffic_active, ambient_active);
      for (auto &foot : feet)
        mixed += foot.voice.mix(out);
      for (auto &speaker : speakers)
        mixed += speaker.voice.mix(out);
      for (auto &sample : out)
        sample = limit(sample * master);
      frames.fetch_add(out.size() / 2, std::memory_order_relaxed);
    }
    active.store(mixed, std::memory_order_relaxed);
    active_traffic.store(traffic_active, std::memory_order_relaxed);
    active_ambient.store(ambient_active, std::memory_order_relaxed);
  }
};

Mixer::Mixer(const Content &c, const fs::path &bus)
    : impl_(std::make_unique<Impl>(c, bus)) {}
Mixer::~Mixer() = default;
void Mixer::configure(const SceneConfig &config) { impl_->configure(config); }
std::uint16_t Mixer::profile(const fs::path &vehicle, ScriptPolicy policy) {
  return impl_->profile(vehicle, policy);
}
std::uint16_t Mixer::ambience(const fs::path &object, ScriptPolicy policy) {
  return impl_->ambience(object, policy);
}
int Mixer::ambience_mode(std::uint16_t profile) const {
  return profile && profile <= impl_->ambient_profiles.size()
             ? impl_->ambient_profiles[profile - 1].mode
             : 0;
}
void Mixer::speech(const SpeechConfig &config) {
  for (auto &speaker : impl_->speakers)
    speaker.waiting.clear();
  impl_->speech.emplace(impl_->content, config);
}
void Mixer::event(std::string_view type, std::string_view name) {
  impl_->event(type, name);
}
void Mixer::update(const Machine &vm, Point3 listener, bool cab, float gain,
                   bool paused, const Scene &scene) {
  impl_->update(vm, listener, cab, gain, paused, scene);
}
void Mixer::render(std::span<float> stereo) noexcept { impl_->render(stereo); }
const Stats &Mixer::stats() const {
  impl_->stats.active = impl_->active.load(std::memory_order_relaxed);
  impl_->stats.traffic_active =
      impl_->active_traffic.load(std::memory_order_relaxed);
  impl_->stats.ambient_active =
      impl_->active_ambient.load(std::memory_order_relaxed);
  impl_->stats.frames = impl_->frames.load(std::memory_order_relaxed);
  return impl_->stats;
}

} // namespace openbus::audio
