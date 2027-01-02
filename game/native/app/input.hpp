#pragma once

#include "interface.hpp"
#include "device_setup.hpp"

#include <SDL3/SDL.h>
#include <map>

namespace openbus::app {

bool hud_editor_event(SettingsPanel&,const MenuContext&,SDL_Window*,const SDL_Event&);
input::Profile load_profile(const Content&, const Options&);

bool driver_panel_event(DriverPanel&, const MenuContext&, SDL_Window*, const SDL_Event&);

class Input {
    Session& sim;
    Presentation& scene;
    Interface& ui;
    SDL_Window* window;
    SDL_Gamepad* gamepad=nullptr;
    SDL_Cursor* driving_cursor=nullptr;
    bool cursor_driving=false;
    input::Devices devices;
    std::unique_ptr<DeviceSetup> setup;
    std::string held;
    std::optional<int> lever;
    std::map<std::string,int> held_actions;
    bool horn=false,alt_tap=false;
    float steer=0;
    std::uint64_t last_hover=0;
    void dispatch(const SDL_Event&);
    void photo_event(const SDL_Event&);
    void key(SDL_Scancode code,bool down);
    void gamepad_button(int button,bool down);
    void release();
    void gear(vehicle::Gear);
    void shift(int);
    void equipment(std::string_view control);
    void open_pad(SDL_JoystickID id);
    void match_gamepad();
    void refresh_hints();
    void configure(bool keyboard=false);
    bool save_event(const SDL_Event&);
    bool driver_event(const SDL_Event&);
    bool duty_event(const SDL_Event&);
    bool command_event(const SDL_Event&);
    void command(MenuAction);
    void toggle_mouse();
    bool mouse_event(const SDL_Event&);
    bool inspector_event(const SDL_Event&);
    void lesson();
    void mapped(std::string_view,bool);
public:
    Input(Session& s,Presentation& p,Interface& h,SDL_Window* w);
    ~Input();
    void event(const SDL_Event&);
    void update_cursor();
    void draw_setup(render::Frame&);
    void settings_controls();
    Point3 flight_direction() const;
    void flight(float seconds);
    vehicle::Controls controls(float dt);
    const input::Devices& controllers() const {return devices;}
};
} // namespace openbus::app
