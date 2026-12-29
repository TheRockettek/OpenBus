#pragma once

#include <array>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace openbus::input {

enum class Axis { Steering, Throttle, Brake, Clutch };
std::string_view name(Axis axis);
std::span<const std::string_view> actions();
bool valid_action(std::string_view name);
bool continuous(std::string_view name);
inline constexpr std::string_view magic="OMSI_NATIVE_CONTROLS 1";

// A signed steering range has three measured positions. A pedal uses only
// center (released) and high (fully pressed), in either electrical direction.
struct Calibration {
    Axis axis{};
    int index=0,low=-32768,center=0,high=32767;
    float deadzone=.02f,exponent=1;
    bool valid() const;
    float convert(int raw) const;
};
struct Binding {
    int button=0;
    int hat_mask=0;   // zero means button. Otherwise up/right/down/left = 1,2,4,8
    std::string action;
};
struct Device {
    std::string selector;  // SDL GUID in lowercase hex, "wheel", or "any"
    int ordinal=0;         // zero based among devices matching this selector
    std::vector<Calibration> axes;
    std::vector<Binding> buttons;
};
// Exact modifier bits: Shift=1, Ctrl=2, Alt=4. -1 preserves legacy
// native bindings that accept any modifier combination.
struct Key {std::string scancode,action; int modifiers=-1;};
struct Profile {
    std::vector<Device> devices;
    std::vector<Key> keys;
    static Profile parse(std::string_view text);
    static Profile load(const std::filesystem::path&);
    static Profile defaults();
    std::string encode() const;
};

struct KeyboardImport {
    std::vector<Key> keys;
    std::vector<std::string> skipped;
};
KeyboardImport parse_omsi_keyboard(std::string_view);
KeyboardImport load_omsi_keyboard(const std::filesystem::path&);

// One complete set of device states at a fixed simulation tick. Steering
// picks the largest magnitude across bindings, pedals take the maximum.
struct Values {
    float steering{},throttle{},brake{},clutch{};
    bool left{},right{};
    void merge(Axis,float value);
    void hold(std::string_view action);
};

} // namespace openbus::input
