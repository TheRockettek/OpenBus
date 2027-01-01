#pragma once

#include "profile.hpp"

#include <SDL3/SDL.h>
#include <functional>
#include <memory>
#include <span>

namespace openbus::input {

struct Port {
    std::unique_ptr<SDL_Joystick,decltype(&SDL_CloseJoystick)> joystick{nullptr,SDL_CloseJoystick};
    std::string name,guid;
    SDL_JoystickID id{};
    int ordinal{},axes{},buttons{},hats{};
    bool wheel{},gamepad{};
    int axis(int i) const;
    bool held(const Binding&) const;
};

class Devices {
    struct Slot {
        std::size_t port{},device{};
        std::vector<bool> down;
    };
    std::vector<Port> connected;
    std::vector<Slot> slots;
    // Modifier slot 8 is the historical any-modifier binding.
    using Chords = std::array<std::string,9>;
    std::array<Chords,SDL_SCANCODE_COUNT> keys;
    std::array<int,SDL_SCANCODE_COUNT> active_keys{};
    int key_slot(SDL_Scancode,SDL_Keymod) const;
    Profile current;
    std::vector<std::string> issues;
public:
    using Signal=std::function<void(std::string_view,bool)>;
    explicit Devices(Profile profile=Profile::defaults());
    void scan();
    void configure(Profile profile);
    bool claimed(SDL_JoystickID id) const;
    const Profile& profile() const {return current;}
    const std::vector<Port>& ports() const {return connected;}
    const std::vector<std::string>& warnings() const {return issues;}
    const Device* mapping(std::size_t port) const;
    std::size_t edit_device(std::size_t port,Profile& draft) const;
    Values values(bool with_keys=true, std::span<const SDL_Scancode> excluded={}) const;
    bool assigned(SDL_Scancode code) const;
    std::string_view keyboard_action(SDL_Scancode,SDL_Keymod) const;
    bool handle(const SDL_Event& e,const Signal&);
    void release(const Signal&);
};

bool reserved(SDL_Scancode, int modifiers=-1);
KeyboardImport desktop_omsi_keyboard(const std::filesystem::path&);
int list_devices(Profile profile,int frames);
int list_devices(const std::filesystem::path& profile,int frames);
} // namespace openbus::input
