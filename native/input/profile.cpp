#include "profile.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace openbus::input {
namespace {
constexpr std::array<std::string_view, 4> axes{"steer", "throttle", "brake",
                                               "clutch"};
constexpr std::array<std::string_view, 4> directions{"up", "right", "down",
                                                     "left"};
constexpr std::size_t limit = 256 * 1024;
constexpr std::string_view controls[] = {
    "steer-left",   "steer-right",   "throttle",      "brake",
    "clutch",       "parking",       "engine",        "front",
    "rear",         "request",       "left",          "right",
    "off",          "hazards",       "horn",          "headlights",
    "high",         "cab-light",     "lights",        "wiper",
    "next",         "previous",      "drive",         "neutral",
    "reverse",      "gear1",         "gear2",         "gear3",
    "gear4",        "gear5",         "gear6",         "gearR",
    "shift-up",     "shift-down",    "view",          "map",
    "cab",          "exterior",      "passenger",     "zoom-in",
    "zoom-out",     "look-center",   "timetable",     "destination",
    "terminal",     "automatic",     "tickets",       "hello",
    "thanks",       "pardon",        "kneel-down",    "kneel-up",
    "retarder",     "retarder-more", "retarder-less", "doors",
    "door1",        "door2",         "door3",         "door4",
    "door5",        "range1",        "range2",        "range3",
    "range-next",   "report",        "climate",       "lesson",
    "wiper-more",   "wiper-less",    "wiper-off",     "washer",
    "heater",       "fan-more",      "fan-less",      "temp-more",
    "temp-less",    "defrost",       "aircon",        "stop-brake",
    "mouse-drive",  "pause",         "camera-next",   "camera-previous",
    "free-camera",  "steer-center",  "select-gear0",  "select-gear1",
    "select-gear2", "select-gear3",  "select-gear4",  "select-gear5",
    "select-gear6", "select-gearR",  "auto-drive",    "auto-neutral",
    "auto-reverse", "aids",          "fare-issue",    "fare-complete",
    "none"};
bool identifier(std::string_view id) {
  return !id.empty() && id.size() <= 160 &&
         std::all_of(id.begin(), id.end(), [](unsigned char c) {
           return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                  (c >= 'A' && c <= 'Z') || c == '_' || c == '-' || c == '.';
         });
}
bool guid(std::string_view id) {
  return id.size() == 32 && id.find_first_not_of("0123456789abcdef") == id.npos;
}
bool sample(int n) { return n >= -32768 && n <= 32767; }
std::string decimal(float value) {
  char buffer[48];
  auto [end, ec] = std::to_chars(buffer, buffer + sizeof buffer, value);
  if (ec != std::errc{})
    throw std::invalid_argument("invalid calibration value");
  return {buffer, end};
}
} // namespace
std::string_view name(Axis axis) {
  return axes.at(static_cast<std::size_t>(axis));
}
std::span<const std::string_view> actions() { return controls; }
bool valid_action(std::string_view action) {
  return std::ranges::find(controls, action) != std::end(controls) ||
         (action.starts_with("trigger:") && identifier(action.substr(8)));
}
bool continuous(std::string_view action) {
  return action == "steer-left" || action == "steer-right" ||
         action == "throttle" || action == "brake" || action == "clutch";
}
bool Calibration::valid() const {
  if (index < 0 || index > 255 || !sample(center) || !sample(high) ||
      std::abs(high - center) < 512 || !(deadzone >= 0 && deadzone <= .8f) ||
      !(exponent >= .25f && exponent <= 4))
    return false;
  return axis != Axis::Steering ||
         (sample(low) && std::abs(low - center) >= 512 &&
          ((low < center && center < high) || (low > center && center > high)));
}
float Calibration::convert(int raw) const {
  if (!valid())
    return 0;
  const int delta = std::clamp(raw, -32768, 32767) - center;
  const bool negative = (delta < 0) != (high < center);
  if (negative && axis != Axis::Steering)
    return 0;
  const int end = negative ? low : high;
  const float linear =
      static_cast<float>(delta) / static_cast<float>(end - center);
  const float fraction =
      std::clamp((linear - deadzone) / (1 - deadzone), 0.f, 1.f);
  const auto value = exponent == 1 ? fraction : std::pow(fraction, exponent);
  return negative ? -value : value;
}

Profile Profile::defaults() {
  Profile p;
  // A wheel's first axis is commonly its steering sensor. Pedal axes
  // need measured endpoints to avoid applying power on an unfamiliar rig.
  p.devices.push_back(
      {"wheel", 0, {{Axis::Steering, 0, -32768, 0, 32767, .025f, 1}}, {}});
  return p;
}
Profile Profile::load(const std::filesystem::path &path) {
  if (!std::filesystem::is_regular_file(path) ||
      std::filesystem::file_size(path) > limit)
    throw std::invalid_argument("expected a controls profile up to 256 KiB: " +
                                path.string());
  std::ifstream file(path, std::ios::binary);
  std::string text(limit + 1, '\0');
  file.read(text.data(), static_cast<std::streamsize>(text.size()));
  if (file.bad() || (!file && !file.eof()))
    throw std::runtime_error("cannot read controls profile: " + path.string());
  text.resize(static_cast<std::size_t>(file.gcount()));
  try {
    return parse(text);
  } catch (const std::exception &ex) {
    throw std::invalid_argument(path.string() + ": " + ex.what());
  }
}
Profile Profile::parse(std::string_view text) {
  if (text.size() > limit || text.find('\0') != text.npos)
    throw std::invalid_argument("invalid controls file length or NUL");
  std::istringstream in{std::string(text)};
  Profile p;
  std::size_t row = 0;
  std::string line;
  auto check = [&](bool ok, std::string_view why) {
    if (!ok)
      throw std::invalid_argument("controls line " + std::to_string(row) +
                                  ": " + std::string(why));
  };
  while (std::getline(in, line)) {
    ++row;
    if (line.ends_with('\r'))
      line.pop_back();
    check(line.size() <= 1024, "line exceeds 1024 bytes");
    if (row == 1) {
      check(line == magic, "invalid header");
      continue;
    }
    std::istringstream s(line);
    s.imbue(std::locale::classic());
    std::string op;
    if (!(s >> op) || op.starts_with('#'))
      continue;
    if (op == "key") {
      Key k;
      check(bool(s >> std::quoted(k.scancode) >> k.action) &&
                !k.scancode.empty() && k.scancode.size() <= 64 &&
                k.scancode.find_first_of("\n\r\t") == k.scancode.npos &&
                valid_action(k.action),
            "invalid key or action");
      s >> std::ws;
      if (s.peek() != std::char_traits<char>::eof() && s.peek() != '#')
        check(bool(s >> k.modifiers) && k.modifiers >= 0 && k.modifiers <= 7,
              "invalid keyboard modifiers");
      check(p.keys.size() < 512 &&
                !std::ranges::any_of(p.keys,
                                     [&](auto &a) {
                                       return a.scancode == k.scancode &&
                                              a.modifiers == k.modifiers;
                                     }),
            "duplicate key or too many bindings");
      p.keys.push_back(std::move(k));
    } else if (op == "device") {
      Device d;
      check(bool(s >> d.selector >> d.ordinal) && d.ordinal >= 0 &&
                d.ordinal < 32 &&
                (d.selector == "wheel" || d.selector == "any" ||
                 guid(d.selector)),
            "expected GUID, wheel or any and ordinal");
      check(p.devices.size() < 32 &&
                !std::ranges::any_of(p.devices,
                                     [&](auto &a) {
                                       return a.selector == d.selector &&
                                              a.ordinal == d.ordinal;
                                     }),
            "duplicate device or device limit");
      p.devices.push_back(std::move(d));
    } else {
      check(!p.devices.empty(), "expected a device before bindings");
      auto &d = p.devices.back();
      if (op == "axis") {
        std::string key;
        Calibration cal;
        check(bool(s >> key >> cal.index), "missing axis or index");
        auto which = std::ranges::find(axes, key);
        check(which != axes.end(), "unknown axis name");
        cal.axis = static_cast<Axis>(which - axes.begin());
        if (cal.axis == Axis::Steering)
          check(bool(s >> cal.low), "missing left position");
        check(
            bool(s >> cal.center >> cal.high >> cal.deadzone >> cal.exponent) &&
                cal.valid(),
            "invalid axis endpoints, dead zone or exponent");
        check(!std::ranges::any_of(d.axes,
                                   [&](auto &a) { return a.axis == cal.axis; }),
              "duplicate output axis on one device");
        d.axes.push_back(cal);
      } else if (op == "button" || op == "hat") {
        Binding b;
        check(bool(s >> b.button) && b.button >= 0 && b.button <= 511,
              "invalid button or hat number");
        if (op == "hat") {
          std::string key;
          check(bool(s >> key), "missing hat direction");
          auto at = std::ranges::find(directions, key);
          check(at != directions.end() && b.button <= 31,
                "expected hat 0..31 and up, right, down or left");
          b.hat_mask = 1 << static_cast<int>(at - directions.begin());
        }
        check(bool(s >> b.action) && valid_action(b.action),
              "unrecognized action");
        check(d.buttons.size() < 512 &&
                  !std::ranges::any_of(d.buttons,
                                       [&](auto &a) {
                                         return a.button == b.button &&
                                                a.hat_mask == b.hat_mask;
                                       }),
              "duplicate button or binding limit");
        d.buttons.push_back(std::move(b));
      } else
        check(false, "expected device, axis, button, hat or key");
    }
    std::string tail;
    check(!(s >> tail) || tail.starts_with('#'), "unexpected trailing text");
  }
  check(row > 0, "empty profile");
  return p;
}

namespace {
// OMSI stores DirectInput scan codes, which are physical key positions. Use
// portable SDL names in the native profile without linking SDL in the reader.
std::string_view dik_name(int code) {
  static constexpr std::string_view standard[] = {"",
                                                  "Escape",
                                                  "1",
                                                  "2",
                                                  "3",
                                                  "4",
                                                  "5",
                                                  "6",
                                                  "7",
                                                  "8",
                                                  "9",
                                                  "0",
                                                  "-",
                                                  "=",
                                                  "Backspace",
                                                  "Tab",
                                                  "Q",
                                                  "W",
                                                  "E",
                                                  "R",
                                                  "T",
                                                  "Y",
                                                  "U",
                                                  "I",
                                                  "O",
                                                  "P",
                                                  "[",
                                                  "]",
                                                  "Return",
                                                  "Left Ctrl",
                                                  "A",
                                                  "S",
                                                  "D",
                                                  "F",
                                                  "G",
                                                  "H",
                                                  "J",
                                                  "K",
                                                  "L",
                                                  ";",
                                                  "'",
                                                  "`",
                                                  "Left Shift",
                                                  "\\",
                                                  "Z",
                                                  "X",
                                                  "C",
                                                  "V",
                                                  "B",
                                                  "N",
                                                  "M",
                                                  ",",
                                                  ".",
                                                  "/",
                                                  "Right Shift",
                                                  "Keypad *",
                                                  "Left Alt",
                                                  "Space",
                                                  "CapsLock",
                                                  "F1",
                                                  "F2",
                                                  "F3",
                                                  "F4",
                                                  "F5",
                                                  "F6",
                                                  "F7",
                                                  "F8",
                                                  "F9",
                                                  "F10",
                                                  "Numlock",
                                                  "ScrollLock",
                                                  "Keypad 7",
                                                  "Keypad 8",
                                                  "Keypad 9",
                                                  "Keypad -",
                                                  "Keypad 4",
                                                  "Keypad 5",
                                                  "Keypad 6",
                                                  "Keypad +",
                                                  "Keypad 1",
                                                  "Keypad 2",
                                                  "Keypad 3",
                                                  "Keypad 0",
                                                  "Keypad .",
                                                  "",
                                                  "",
                                                  "NonUSBackslash",
                                                  "F11",
                                                  "F12"};
  if (code >= 0 && static_cast<std::size_t>(code) < std::size(standard))
    return standard[static_cast<std::size_t>(code)];
  switch (code) {
  case 156:
    return "Keypad Enter";
  case 157:
    return "Right Ctrl";
  case 181:
    return "Keypad /";
  case 183:
    return "PrintScreen";
  case 184:
    return "Right Alt";
  case 197:
    return "Pause";
  case 199:
    return "Home";
  case 200:
    return "Up";
  case 201:
    return "PageUp";
  case 203:
    return "Left";
  case 205:
    return "Right";
  case 207:
    return "End";
  case 208:
    return "Down";
  case 209:
    return "PageDown";
  case 210:
    return "Insert";
  case 211:
    return "Delete";
  default:
    return {};
  }
}

std::string omsi_action(std::string_view event) {
  static constexpr std::pair<std::string_view, std::string_view> aliases[] = {
      {"throttle", "throttle"},
      {"throttle_amplify", "throttle"},
      {"brake", "brake"},
      {"clutch", "clutch"},
      {"steering_left", "steer-left"},
      {"steering_right", "steer-right"},
      {"steering_neutral", "steer-center"},
      {"parking_brake_toggle", "parking"},
      {"horn", "horn"},
      {"blinker_left_set", "left"},
      {"blinker_right_set", "right"},
      {"blinker_off", "off"},
      {"blinker_warn_toggle", "hazards"},
      {"kw_scheinwerfer_toggle", "headlights"},
      {"kw_fernlicht_toggle", "high"},
      {"kw_m_enginestart", "engine"},
      {"kw_wipermode_up", "wiper"},
      {"cp_fahrerlicht_toggle", "cab-light"},
      {"kw_s_R", "select-gearR"},
      {"kw_s_N", "select-gear0"},
      {"kw_s_1", "select-gear1"},
      {"kw_s_2", "select-gear2"},
      {"kw_s_3", "select-gear3"},
      {"kw_s_4", "select-gear4"},
      {"kw_s_5", "select-gear5"},
      {"kw_s_6", "select-gear6"},
      {"kw_s_plus", "shift-up"},
      {"kw_s_minus", "shift-down"},
      {"automatic_R", "auto-reverse"},
      {"automatic_N", "auto-neutral"},
      {"automatic_D", "auto-drive"},
      {"automatic_1", "range1"},
      {"automatic_2", "range2"},
      {"bus_dooraft", "rear"},
      {"view_set_driver", "cab"},
      {"view_set_passenger", "passenger"},
      {"view_set_outside", "exterior"},
      {"view_set_map", "map"},
      {"view_set_ego", "free-camera"},
      {"view_toggle_viewpoint", "view"},
      {"view_set_schedule", "timetable"},
      {"view_set_ticketselling", "terminal"},
      {"view_reset_direction", "look-center"},
      {"view_reset_all_directions", "look-center"},
      {"view_interiorcam_minus", "camera-previous"},
      {"view_interiorcam_plus", "camera-next"},
      {"sim_pause", "pause"},
      {"toggel_mouse_ctrl", "mouse-drive"},
      {"view_toggle_informationdisplay", "aids"},
      {"ticket_give", "fare-issue"},
      {"change_give", "fare-complete"}};
  for (const auto &[source, action] : aliases)
    if (source == event)
      return std::string(action);
  // Vehicle-specific authored script events retain their exact trigger names.
  if (identifier(event) &&
      (event.starts_with("cp_") || event.starts_with("bus_") ||
       event.starts_with("kw_") || event.starts_with("IBIS_") ||
       event.starts_with("cashdesk_") || event.starts_with("taster_")))
    return "trigger:" + std::string(event);
  return {};
}
} // namespace

KeyboardImport parse_omsi_keyboard(std::string_view text) {
  if (text.size() > limit || text.find('\0') != text.npos)
    throw std::invalid_argument("invalid OMSI keyboard file length or NUL");
  std::istringstream in{std::string(text)};
  KeyboardImport result;
  std::string line;
  bool game = false;
  const auto next = [&]() {
    std::string value;
    while (std::getline(in, value)) {
      if (value.size() > 1024)
        throw std::invalid_argument("OMSI keyboard line exceeds 1024 bytes");
      const auto begin = value.find_first_not_of(" \t\r");
      if (begin != value.npos)
        return value.substr(begin, value.find_last_not_of(" \t\r") - begin + 1);
    }
    throw std::invalid_argument("truncated OMSI keyboard entry");
  };
  const auto integer = [](const std::string &value) {
    int n = 0;
    const auto [end, error] =
        std::from_chars(value.data(), value.data() + value.size(), n);
    if (error != std::errc{} || end != value.data() + value.size())
      throw std::invalid_argument("invalid OMSI keyboard scan code or flags");
    return n;
  };
  while (std::getline(in, line)) {
    if (line.size() > 1024)
      throw std::invalid_argument("OMSI keyboard line exceeds 1024 bytes");
    if (line.ends_with('\r'))
      line.pop_back();
    if (line == "[game]")
      game = true;
    if (line != "[entry]")
      continue;
    const auto event = next();
    const int code = integer(next());
    const int flags = integer(next());
    auto action = omsi_action(event);
    auto name = dik_name(code);
    // Bit zero is the OMSI hold/repeat flag; bits one and two request
    // Shift and Ctrl. Native continuous actions and trigger releases own holds.
    const int modifiers = flags >> 1;
    const bool reserved = code == 1 || code == 65 || code == 68 || code == 88 ||
                          code == 55 || code == 197 ||
                          (code == 59 && modifiers != 0);
    if (action.empty() || name.empty() || reserved || flags < 0 || flags > 7 ||
        std::ranges::any_of(result.keys, [&](const Key &k) {
          return k.scancode == name && k.modifiers == modifiers;
        })) {
      result.skipped.push_back(event);
      continue;
    }
    if (result.keys.size() >= 512)
      throw std::invalid_argument("too many OMSI keyboard bindings");
    result.keys.push_back({std::string(name), std::move(action), modifiers});
  }
  if (!game || result.keys.empty())
    throw std::invalid_argument("no usable OMSI keyboard bindings");
  return result;
}

KeyboardImport load_omsi_keyboard(const std::filesystem::path &path) {
  if (!std::filesystem::is_regular_file(path) ||
      std::filesystem::file_size(path) > limit)
    throw std::invalid_argument("expected OMSI Inputs/keyboard.cfg");
  std::ifstream file(path, std::ios::binary);
  std::string text(limit + 1, '\0');
  file.read(text.data(), static_cast<std::streamsize>(text.size()));
  if (file.bad() || (!file && !file.eof()))
    throw std::runtime_error("cannot read OMSI keyboard config");
  text.resize(static_cast<std::size_t>(file.gcount()));
  return parse_omsi_keyboard(text);
}

std::string Profile::encode() const {
  std::ostringstream s;
  s.imbue(std::locale::classic());
  s << magic << '\n';
  for (const auto &k : keys) {
    s << "key " << std::quoted(k.scancode) << ' ' << k.action;
    if (k.modifiers >= 0)
      s << ' ' << k.modifiers;
    s << '\n';
  }
  for (const auto &d : devices) {
    s << "device " << d.selector << ' ' << d.ordinal << '\n';
    for (const auto &c : d.axes) {
      s << "axis " << name(c.axis) << ' ' << c.index << ' ';
      if (c.axis == Axis::Steering)
        s << c.low << ' ';
      s << c.center << ' ' << c.high << ' ' << decimal(c.deadzone) << ' '
        << decimal(c.exponent) << '\n';
    }
    for (const auto &b : d.buttons) {
      if (b.hat_mask) {
        s << "hat " << b.button << ' ';
        const auto mask = static_cast<unsigned>(b.hat_mask);
        if (!std::has_single_bit(mask) || mask > 8)
          throw std::invalid_argument("invalid hat direction");
        s << directions[static_cast<std::size_t>(std::countr_zero(mask))];
      } else
        s << "button " << b.button;
      s << ' ' << b.action << '\n';
    }
  }
  return s.str();
}

void Values::merge(Axis axis, float value) {
  switch (axis) {
  case Axis::Steering:
    if (std::abs(value) > std::abs(steering))
      steering = value;
    break;
  case Axis::Throttle:
    throttle = std::max(throttle, value);
    break;
  case Axis::Brake:
    brake = std::max(brake, value);
    break;
  case Axis::Clutch:
    clutch = std::max(clutch, value);
    break;
  }
}
void Values::hold(std::string_view action) {
  if (action == "steer-left")
    left = true;
  else if (action == "steer-right")
    right = true;
  else if (action == "throttle")
    throttle = 1;
  else if (action == "brake")
    brake = 1;
  else if (action == "clutch")
    clutch = 1;
}

} // namespace openbus::input
