#include "wheel.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace openbus::vehicle::wheel {
namespace {
constexpr Uint32 lifetime_ms = 180;
constexpr Uint64 refresh_ms = 80;

struct Haptics {
  Haptics() {
    if (!SDL_InitSubSystem(SDL_INIT_HAPTIC))
      throw std::runtime_error(SDL_GetError());
  }
  ~Haptics() { SDL_QuitSubSystem(SDL_INIT_HAPTIC); }
};

class SDLDevice final : public Device {
  Haptics subsystem;
  std::unique_ptr<SDL_Joystick, decltype(&SDL_CloseJoystick)> stick{
      nullptr, SDL_CloseJoystick};
  std::unique_ptr<SDL_Haptic, decltype(&SDL_CloseHaptic)> channel{
      nullptr, SDL_CloseHaptic};

public:
  explicit SDLDevice(SDL_JoystickID id) {
    stick.reset(SDL_OpenJoystick(id));
    if (!stick || !SDL_JoystickConnected(stick.get()))
      throw std::runtime_error("wheel disconnected");
    if (!SDL_IsJoystickHaptic(stick.get()))
      throw std::runtime_error("no SDL haptic support");
    channel.reset(SDL_OpenHapticFromJoystick(stick.get()));
    if (!channel)
      throw std::runtime_error(SDL_GetError());
  }
  Uint32 features() const override {
    return SDL_GetHapticFeatures(channel.get());
  }
  int capacity() const override {
    return std::min(SDL_GetMaxHapticEffects(channel.get()),
                    SDL_GetMaxHapticEffectsPlaying(channel.get()));
  }
  SDL_HapticEffectID create(const SDL_HapticEffect &e) override {
    return SDL_CreateHapticEffect(channel.get(), &e);
  }
  bool update(SDL_HapticEffectID i, const SDL_HapticEffect &e) override {
    return SDL_UpdateHapticEffect(channel.get(), i, &e);
  }
  bool run(SDL_HapticEffectID i) override {
    return SDL_RunHapticEffect(channel.get(), i, 1);
  }
  void release(SDL_HapticEffectID i) override {
    SDL_StopHapticEffect(channel.get(), i);
    SDL_DestroyHapticEffect(channel.get(), i);
  }
};

float unit(float x) { return std::isfinite(x) ? std::clamp(x, 0.f, 1.f) : 0.f; }

// Invert the profile's steering conversion so an offset follows the
// calibrated direction and endpoints. Neutral maps to measured centre.
Sint16 position(float x, const input::Calibration &a) {
  const double span = x < 0 ? a.low - a.center : a.high - a.center;
  const double u = unit(std::abs(x));
  const auto t =
      u > 0 ? a.deadzone + (1. - a.deadzone) * std::pow(u, 1. / a.exponent)
            : 0.;
  return static_cast<Sint16>(std::lround(a.center + span * t));
}

SDL_HapticEffect condition(SDL_HapticEffectType kind, float value,
                           float maximum, Sint16 centre) {
  SDL_HapticEffect effect{};
  auto &c = effect.condition;
  c.type = kind;
  c.direction.type = SDL_HAPTIC_STEERING_AXIS;
  c.length = lifetime_ms;
  c.right_coeff[0] = c.left_coeff[0] =
      static_cast<Sint16>(std::lround(unit(value) * 32767));
  c.right_sat[0] = c.left_sat[0] =
      static_cast<Uint16>(std::lround(unit(maximum) * 65535));
  c.center[0] = centre;
  if (!c.right_coeff[0] || !c.right_sat[0])
    c.type = 0;
  return effect;
}

SDL_HapticEffect vibration(const Feedback &f) {
  SDL_HapticEffect effect{};
  auto &p = effect.periodic;
  p.type = SDL_HAPTIC_SINE;
  p.direction.type = SDL_HAPTIC_STEERING_AXIS;
  p.length = lifetime_ms;
  p.period = static_cast<Uint16>(
      std::clamp(std::lround(f.period_us / 1000.), 1L, 65535L));
  p.magnitude = static_cast<Sint16>(std::lround(unit(f.vibration) * 32767));
  if (!p.magnitude || !f.period_us)
    p.type = 0;
  return effect;
}

bool changed(const SDL_HapticEffect &a, const SDL_HapticEffect &b) {
  if (a.type == SDL_HAPTIC_SINE)
    return a.periodic.period != b.periodic.period ||
           a.periodic.magnitude != b.periodic.magnitude;
  return a.condition.center[0] != b.condition.center[0] ||
         a.condition.left_coeff[0] != b.condition.left_coeff[0] ||
         a.condition.left_sat[0] != b.condition.left_sat[0];
}
} // namespace

Adapter::Adapter(const input::Devices &inputs, unsigned port, Factory factory)
    : open(std::move(factory)) {
  if (port >= inputs.ports().size()) {
    disable("selected device is absent");
    return;
  }
  const auto &p = inputs.ports()[port];
  if (!p.wheel) {
    disable("selected device is not an SDL wheel");
    return;
  }
  id = p.id;
  if (!open)
    open = [](SDL_JoystickID token) {
      return std::make_unique<SDLDevice>(token);
    };
}
Adapter::~Adapter() { release(); }

void Adapter::stop(Effect &e) {
  if (e.handle >= 0) {
    device->release(e.handle);
    e = {};
  }
}
void Adapter::release() {
  for (auto &e : effects)
    stop(e);
}
void Adapter::disable(std::string_view reason) {
  release();
  device.reset();
  id = 0;
  std::cerr << "Wheel feedback disabled: " << reason << '\n';
}
void Adapter::event(const SDL_Event &e) {
  if (!id)
    return;
  if (e.type == SDL_EVENT_JOYSTICK_REMOVED && e.jdevice.which == id)
    return disable(
        "selected wheel disconnected. Restart to select another wheel");
  if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST)
    focused = false;
  if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED)
    focused = true;
  if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST ||
      e.type == SDL_EVENT_WINDOW_MINIMIZED ||
      e.type == SDL_EVENT_WINDOW_HIDDEN || e.type == SDL_EVENT_QUIT ||
      e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
    release();
}

void Adapter::update(const input::Devices &inputs, const Feedback &f,
                     bool active, Uint64 now) {
  if (!id)
    return;
  if (!focused || !active)
    return release();
  // Re-resolve the initial instance, never the port number. A rescan may
  // reorder devices, release joystick handles or change their bindings.
  const auto &ports = inputs.ports();
  auto it = std::ranges::find(ports, id, &input::Port::id);
  if (it == ports.end() || !it->wheel ||
      !SDL_JoystickConnected(it->joystick.get()))
    return disable("selected wheel no longer connected");
  const auto *mapping =
      inputs.mapping(static_cast<std::size_t>(it - ports.begin()));
  const input::Calibration *steering = nullptr;
  if (mapping)
    for (const auto &axis : mapping->axes)
      if (axis.axis == input::Axis::Steering && axis.valid() &&
          axis.index < it->axes)
        steering = &axis;
  if (!steering)
    return disable("no calibrated steering axis on selected wheel");
  std::array<SDL_HapticEffect, 3> wanted{
      condition(SDL_HAPTIC_SPRING, f.spring, f.saturation,
                position(f.centre, *steering)),
      condition(SDL_HAPTIC_FRICTION, f.friction, 1, 0), vibration(f)};
  if (!wanted[0].type && !wanted[1].type && !wanted[2].type)
    return release();
  if (!device) {
    try {
      device = open(id);
    } catch (const std::exception &ex) {
      return disable(ex.what());
    }
    if (!device || device->capacity() <= 0 ||
        !(device->features() &
          (SDL_HAPTIC_SPRING | SDL_HAPTIC_FRICTION | SDL_HAPTIC_SINE)))
      return disable("no supported spring, friction or sine effects");
    const auto features = device->features();
    std::cout << "wheel_feedback_id=" << id
              << " spring_supported=" << bool(features & SDL_HAPTIC_SPRING)
              << " friction_supported=" << bool(features & SDL_HAPTIC_FRICTION)
              << " vibration_supported=" << bool(features & SDL_HAPTIC_SINE)
              << " effect_slots=" << device->capacity() << '\n';
  }
  // Free slots before creating new effects. Limited devices prioritize
  // the spring, then low-speed drag, then optional scripted vibration.
  int free = device->capacity();
  const auto mask = device->features();
  for (std::size_t i = 0; i < effects.size(); ++i) {
    if ((wanted[i].type & mask) && free > 0)
      --free;
    else {
      wanted[i].type = 0;
      stop(effects[i]);
    }
  }
  for (std::size_t i = 0; i < effects.size(); ++i) {
    const auto &data = wanted[i];
    if (!data.type)
      continue;
    auto &e = effects[i];
    const bool create = e.handle < 0;
    if (create) {
      e.handle = device->create(data);
      if (e.handle < 0)
        return disable("effect creation failed");
    } else if (changed(e.data, data) && !device->update(e.handle, data)) {
      return disable("effect update failed");
    }
    e.data = data;
    // All hardware commands are finite. A blocked renderer cannot leave
    // a live infinite-duration actuator effect behind.
    if (create || now - e.last_start >= refresh_ms) {
      if (!device->run(e.handle))
        return disable("effect playback failed");
      e.last_start = now;
    }
  }
}

} // namespace openbus::vehicle::wheel
