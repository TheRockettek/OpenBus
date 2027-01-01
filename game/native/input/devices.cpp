#include "devices.hpp"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace openbus::input {
namespace {
constexpr auto unassigned = static_cast<std::size_t>(-1);
bool match(const Port &p, const Device &d) {
  return d.selector == "any" || (d.selector == "wheel" && p.wheel) ||
         d.selector == p.guid;
}
std::size_t locate(const std::vector<Port> &ports, const Device &d) {
  int seen = 0;
  for (std::size_t i = 0; i < ports.size(); ++i)
    if (match(ports[i], d) && seen++ == d.ordinal)
      return i;
  return unassigned;
}
void report(const Devices &devices, std::ostream &out) {
  out << "index\tGUID\tordinal\taxes\tbuttons\thats\ttype\tmapped\tname\n";
  for (std::size_t i = 0; i < devices.ports().size(); ++i) {
    const auto &p = devices.ports()[i];
    out << i << '\t' << p.guid << '\t' << p.ordinal << '\t' << p.axes << '\t'
        << p.buttons << '\t' << p.hats << '\t'
        << (p.wheel     ? "wheel"
            : p.gamepad ? "gamepad"
                        : "joystick")
        << '\t' << devices.claimed(p.id) << '\t' << p.name << '\n';
  }
  if (devices.ports().empty())
    out << "No joystick, wheel or gamepad detected\n";
  for (const auto &warning : devices.warnings())
    std::cerr << "Controls: " << warning << '\n';
  out.flush();
}
} // namespace

bool reserved(SDL_Scancode k, int modifiers) {
  // An imported bare F1 selects the driver view. Ctrl/Shift+F1 stay reserved.
  if (k == SDL_SCANCODE_F1 && modifiers == 0)
    return false;
  switch (k) {
  case SDL_SCANCODE_UNKNOWN:
  case SDL_SCANCODE_ESCAPE:
  case SDL_SCANCODE_F1:
  case SDL_SCANCODE_F7:
  case SDL_SCANCODE_F10:
  case SDL_SCANCODE_F12:
  case SDL_SCANCODE_KP_MULTIPLY:
  case SDL_SCANCODE_PAUSE:
    return true;
  default:
    return false;
  }
}

int Port::axis(int i) const {
  if (i < 0 || i >= axes || !joystick)
    return 0;
  return SDL_GetJoystickAxis(joystick.get(), i);
}
bool Port::held(const Binding &b) const {
  if (!joystick || b.button < 0)
    return false;
  if (b.hat_mask)
    return b.button < hats &&
           (SDL_GetJoystickHat(joystick.get(), b.button) & b.hat_mask);
  return b.button < buttons && SDL_GetJoystickButton(joystick.get(), b.button);
}

Devices::Devices(Profile profile) : current(std::move(profile)) { scan(); }

void Devices::scan() {
  std::vector<Port> ports;
  int n = 0;
  auto list = std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)>(
      SDL_GetJoysticks(&n), SDL_free);
  std::vector<std::string> errors;
  if (!list)
    errors.emplace_back(SDL_GetError());
  if (list)
    for (int j = 0; j < n; ++j) {
      const auto id = list.get()[j];
      Port p;
      p.joystick.reset(SDL_OpenJoystick(id));
      if (!p.joystick) {
        errors.emplace_back(SDL_GetError());
        continue;
      }
      p.id = id;
      auto stick = p.joystick.get();
      p.axes = std::clamp(SDL_GetNumJoystickAxes(stick), 0, 256);
      p.buttons = std::clamp(SDL_GetNumJoystickButtons(stick), 0, 512);
      p.hats = std::clamp(SDL_GetNumJoystickHats(stick), 0, 32);
      p.wheel = SDL_GetJoystickType(stick) == SDL_JOYSTICK_TYPE_WHEEL;
      p.gamepad = SDL_IsGamepad(id);
      char idtext[33]{};
      SDL_GUIDToString(SDL_GetJoystickGUID(stick), idtext, sizeof idtext);
      p.guid = idtext;
      if (const char *name = SDL_GetJoystickName(stick))
        p.name = name;
      std::replace_if(
          p.name.begin(), p.name.end(), [](unsigned char c) { return c < 32; },
          ' ');
      for (auto &previous : ports)
        if (p.guid == previous.guid)
          ++p.ordinal;
      ports.push_back(std::move(p));
    }
  connected = std::move(ports);
  configure(current);
  issues.insert(issues.end(), errors.begin(), errors.end());
}

void Devices::configure(Profile profile) {
  std::array<Chords, SDL_SCANCODE_COUNT> pending_keys;
  std::vector<Slot> pending;
  std::vector<std::string> warnings;
  for (const auto &k : profile.keys) {
    const auto code = SDL_GetScancodeFromName(k.scancode.c_str());
    const int slot = k.modifiers == -1 ? 8 : k.modifiers;
    if (reserved(code, k.modifiers) || code >= SDL_SCANCODE_COUNT || slot < 0 ||
        slot > 8 || !pending_keys[code][static_cast<std::size_t>(slot)].empty())
      throw std::invalid_argument(
          "unknown, reserved or duplicate physical key: " + k.scancode);
    pending_keys[code][static_cast<std::size_t>(slot)] = k.action;
  }
  for (std::size_t i = 0; i < profile.devices.size(); ++i) {
    const auto &d = profile.devices[i];
    const auto j = locate(connected, d);
    if (j == unassigned) {
      if (d.selector != "wheel" || d.ordinal != 0 || d.axes.size() != 1 ||
          !d.buttons.empty())
        warnings.push_back("No matching device " + d.selector + " number " +
                           std::to_string(d.ordinal));
      continue;
    }
    const auto &p = connected[j];
    if (std::ranges::any_of(pending,
                            [&](const auto &slot) { return slot.port == j; })) {
      warnings.push_back("Ignoring overlapping device selector for " + p.name);
      continue;
    }
    for (const auto &a : d.axes)
      if (a.index >= p.axes)
        warnings.push_back("Missing axis " + std::to_string(a.index) + " on " +
                           p.name);
    for (const auto &b : d.buttons)
      if (b.button >= (b.hat_mask ? p.hats : p.buttons))
        warnings.push_back("Missing control " + std::to_string(b.button) +
                           " on " + p.name);
    pending.push_back({j, i, std::vector<bool>(d.buttons.size())});
  }
  slots = std::move(pending);
  keys = std::move(pending_keys);
  active_keys.fill(-1);
  current = std::move(profile);
  issues = std::move(warnings);
}
bool Devices::claimed(SDL_JoystickID id) const {
  for (auto &slot : slots)
    if (connected[slot.port].id == id)
      return true;
  return false;
}
const Device *Devices::mapping(std::size_t port) const {
  for (const auto &slot : slots)
    if (slot.port == port)
      return &current.devices[slot.device];
  return nullptr;
}
std::size_t Devices::edit_device(std::size_t index, Profile &draft) const {
  const auto &p = connected.at(index);
  for (std::size_t i = 0; i < draft.devices.size(); ++i) {
    auto &d = draft.devices[i];
    if (index != locate(connected, d))
      continue;
    d.selector = p.guid;
    d.ordinal = p.ordinal;
    return i;
  }
  draft.devices.push_back({p.guid, p.ordinal, {}, {}});
  return draft.devices.size() - 1;
}
bool Devices::assigned(SDL_Scancode code) const {
  return code > SDL_SCANCODE_UNKNOWN && code < SDL_SCANCODE_COUNT &&
         std::ranges::any_of(
             keys[code], [](const auto &action) { return !action.empty(); });
}
int Devices::key_slot(SDL_Scancode code, SDL_Keymod mod) const {
  if (!assigned(code))
    return -1;
  const auto index = static_cast<std::size_t>(bool(mod & SDL_KMOD_SHIFT) +
                                              2 * bool(mod & SDL_KMOD_CTRL) +
                                              4 * bool(mod & SDL_KMOD_ALT));
  if (!keys[code][index].empty())
    return static_cast<int>(index);
  // SDL reports a modifier key as already active on its own press. Accept
  // an authored bare modifier binding if no explicit self-chord exists.
  std::size_t own = 0;
  if (code == SDL_SCANCODE_LSHIFT || code == SDL_SCANCODE_RSHIFT)
    own = 1;
  else if (code == SDL_SCANCODE_LCTRL || code == SDL_SCANCODE_RCTRL)
    own = 2;
  else if (code == SDL_SCANCODE_LALT || code == SDL_SCANCODE_RALT)
    own = 4;
  if (own && !keys[code][index & ~own].empty())
    return static_cast<int>(index & ~own);
  return keys[code][8].empty() ? -1 : 8;
}
std::string_view Devices::keyboard_action(SDL_Scancode code,
                                          SDL_Keymod mod) const {
  const int slot = key_slot(code, mod);
  return slot < 0 ? std::string_view{}
                  : keys[code][static_cast<std::size_t>(slot)];
}
Values Devices::values(bool with_keys,
                       std::span<const SDL_Scancode> excluded) const {
  Values v;
  for (const auto &slot : slots) {
    const auto &p = connected[slot.port];
    const auto &d = current.devices[slot.device];
    if (!SDL_JoystickConnected(p.joystick.get()))
      continue;
    for (const auto &a : d.axes)
      if (a.index < p.axes)
        v.merge(a.axis, a.convert(p.axis(a.index)));
    for (const auto &b : d.buttons)
      if (continuous(b.action) && p.held(b))
        v.hold(b.action);
  }
  if (with_keys) {
    const auto *state = SDL_GetKeyboardState(nullptr);
    for (std::size_t i = 1; i < keys.size(); ++i) {
      if (active_keys[i] < 0 && !state[i])
        continue;
      if (!excluded.empty() &&
          std::ranges::find(excluded, static_cast<SDL_Scancode>(i)) !=
              excluded.end())
        continue;
      const auto slot = active_keys[i];
      if (slot >= 0)
        v.hold(keys[i][static_cast<std::size_t>(slot)]);
      else if (state[i] && !keys[i][8].empty())
        v.hold(keys[i][8]);
    }
  }
  return v;
}
bool Devices::handle(const SDL_Event &e, const Signal &signal) {
  if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP) {
    const auto code = e.key.scancode;
    if (!assigned(code))
      return false;
    auto &active = active_keys[code];
    if (!e.key.down) {
      if (active < 0)
        return false;
      const auto slot = std::exchange(active, -1);
      signal(keys[code][static_cast<std::size_t>(slot)], false);
      return true;
    }
    const int slot = key_slot(code, e.key.mod);
    if (active >= 0)
      return true;
    if (slot < 0)
      return false;
    if (!e.key.repeat) {
      active = slot;
      signal(keys[code][static_cast<std::size_t>(slot)], true);
    }
    return true;
  }
  const bool hat = e.type == SDL_EVENT_JOYSTICK_HAT_MOTION;
  if (!hat && e.type != SDL_EVENT_JOYSTICK_BUTTON_DOWN &&
      e.type != SDL_EVENT_JOYSTICK_BUTTON_UP)
    return false;
  for (auto &slot : slots) {
    const auto &p = connected[slot.port];
    if (p.id != (hat ? e.jhat.which : e.jbutton.which))
      continue;
    const auto &d = current.devices[slot.device];
    for (std::size_t i = 0; i < d.buttons.size(); ++i) {
      const auto &b = d.buttons[i];
      if (bool(b.hat_mask) != hat ||
          b.button != (hat ? e.jhat.hat : e.jbutton.button))
        continue;
      const bool pressed =
          hat ? bool(b.hat_mask & e.jhat.value) : e.jbutton.down;
      if (slot.down[i] != pressed) {
        slot.down[i] = pressed;
        signal(b.action, pressed);
      }
    }
    return true;
  }
  return false;
}
void Devices::release(const Signal &signal) {
  for (std::size_t i = 0; i < keys.size(); ++i)
    if (active_keys[i] >= 0) {
      const auto slot = std::exchange(active_keys[i], -1);
      signal(keys[i][static_cast<std::size_t>(slot)], false);
    }
  for (auto &slot : slots)
    for (std::size_t i = 0; i < slot.down.size(); ++i)
      if (slot.down[i]) {
        slot.down[i] = false;
        signal(current.devices[slot.device].buttons[i].action, false);
      }
}

KeyboardImport desktop_omsi_keyboard(const std::filesystem::path &file) {
  auto result = load_omsi_keyboard(file);
  std::erase_if(result.keys, [&](const auto &k) {
    const auto code = SDL_GetScancodeFromName(k.scancode.c_str());
    if (reserved(code, k.modifiers) || code >= SDL_SCANCODE_COUNT) {
      result.skipped.push_back(k.action + " (" + k.scancode + ")");
      return true;
    }
    return false;
  });
  if (result.keys.empty())
    throw std::invalid_argument("no supported OMSI keyboard keys");
  return result;
}

int list_devices(const std::filesystem::path &file, int frames) {
  return list_devices(file.empty()     ? Profile::defaults()
                      : file == "none" ? Profile{}
                                       : Profile::load(file),
                      frames);
}

int list_devices(Profile profile, int frames) {
  if (!SDL_Init(SDL_INIT_GAMEPAD))
    throw std::runtime_error(SDL_GetError());
  struct Quit {
    ~Quit() { SDL_Quit(); }
  } quit;
  Devices devices(std::move(profile));
  report(devices, std::cout);
  for (int tick = 0; tick < frames; ++tick) {
    SDL_Event e;
    bool refresh = false;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT)
        return 0;
      if (e.type == SDL_EVENT_JOYSTICK_ADDED ||
          e.type == SDL_EVENT_JOYSTICK_REMOVED)
        refresh = true;
    }
    if (refresh)
      devices.scan();
    if (refresh && tick)
      report(devices, std::cout);
    const auto &ports = devices.ports();
    for (std::size_t i = 0; i < ports.size(); ++i) {
      auto &p = ports[i];
      std::cout << "tick=" << tick << " index=" << i << " axes";
      for (int a = 0; a < p.axes; ++a)
        std::cout << ' ' << a << '=' << p.axis(a);
      std::cout << " buttons";
      for (int b = 0; b < p.buttons; ++b)
        if (p.held({b, 0, {}}))
          std::cout << ' ' << b;
      for (int h = 0; h < p.hats; ++h)
        std::cout << " hat" << h << '='
                  << int(SDL_GetJoystickHat(p.joystick.get(), h));
      std::cout << '\n';
    }
    auto value = devices.values(false);
    std::cout << "steer=" << value.steering << " throttle=" << value.throttle
              << " brake=" << value.brake << " clutch=" << value.clutch
              << std::endl;
    if (tick + 1 < frames)
      SDL_Delay(20);
  }
  return 0;
}
} // namespace openbus::input
