#include "audio.hpp"

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_init.h>

#include <algorithm>
#include <array>
#include <stdexcept>

namespace openbus::audio {

namespace {
std::runtime_error device_error(const char *operation) {
  return std::runtime_error(std::string(operation) + ": " + SDL_GetError());
}

struct AudioSubsystem {
  AudioSubsystem() {
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
      throw device_error("SDL audio initialization");
  }
  ~AudioSubsystem() { SDL_QuitSubSystem(SDL_INIT_AUDIO); }
};

class StreamLock {
  SDL_AudioStream *stream;

public:
  explicit StreamLock(SDL_AudioStream *s) : stream(s) {
    if (!SDL_LockAudioStream(s))
      throw device_error("locking SDL audio stream");
  }
  ~StreamLock() { SDL_UnlockAudioStream(stream); }
};

void SDLCALL pull(void *user, SDL_AudioStream *stream, int additional_bytes,
                  int) noexcept {
  auto &mixer = *static_cast<Mixer *>(user);
  constexpr int frame_bytes = 2 * sizeof(float);
  std::array<float, 2048> block;
  while (additional_bytes > 0) {
    const auto requested =
        std::min(additional_bytes, static_cast<int>(sizeof(block)));
    const auto bytes =
        (requested + frame_bytes - 1) / frame_bytes * frame_bytes;
    mixer.render(
        {block.data(), static_cast<std::size_t>(bytes) / sizeof(float)});
    if (!SDL_PutAudioStreamData(stream, block.data(), bytes))
      return;
    additional_bytes -= bytes;
  }
}
} // namespace

struct Player::Impl {
  AudioSubsystem subsystem;
  Mixer mixer;
  std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)> stream{
      nullptr, SDL_DestroyAudioStream};

  Impl(const Content &c, const std::filesystem::path &bus) : mixer(c, bus) {
    constexpr SDL_AudioSpec stereo{SDL_AUDIO_F32, 2, Mixer::sample_rate};
    stream.reset(SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
                                           &stereo, pull, &mixer));
    if (!stream)
      throw device_error("opening SDL playback");
    if (!SDL_ResumeAudioStreamDevice(stream.get()))
      throw device_error("starting SDL playback");
  }
};

Player::Player(const Content &c, const std::filesystem::path &bus)
    : impl_(std::make_unique<Impl>(c, bus)) {}
Player::~Player() = default;
void Player::configure(const SceneConfig &config) {
  impl_->mixer.configure(config);
}
void Player::prefetch_profile(const std::filesystem::path &vehicle,
                              ScriptPolicy policy) {
  impl_->mixer.prefetch_profile(vehicle, policy);
}
std::uint16_t Player::profile(const std::filesystem::path &vehicle,
                              ScriptPolicy policy) {
  return impl_->mixer.profile(vehicle, policy);
}
std::uint16_t Player::ambience(const std::filesystem::path &object,
                               ScriptPolicy policy) {
  return impl_->mixer.ambience(object, policy);
}
int Player::ambience_mode(std::uint16_t profile) const {
  return impl_->mixer.ambience_mode(profile);
}
void Player::speech(const SpeechConfig &config) { impl_->mixer.speech(config); }
void Player::event(std::string_view kind, std::string_view name) {
  // Resolving an announcement can do disk I/O. The callback sees an
  // immutable clip pointer only after the next synchronized update.
  impl_->mixer.event(kind, name);
}
void Player::update(const Machine &vm, Point3 listener, bool cab, float gain,
                    bool paused, const Scene &scene) {
  StreamLock guard(impl_->stream.get());
  impl_->mixer.update(vm, listener, cab, gain, paused, scene);
}
const Stats &Player::stats() const { return impl_->mixer.stats(); }

} // namespace openbus::audio
