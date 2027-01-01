#pragma once

#include "menu_context.hpp"
#include "input/devices.hpp"
#include "render/frame.hpp"

namespace openbus::app {

class DeviceSetup {
    enum class Step { Choose, First, Right, Button, Key };
    MenuContext context;
    input::Devices& devices;
    input::Profile draft;
    std::vector<std::string> action_choices;
    void refresh_actions();
    Step step=Step::Choose;
    std::size_t port=0,item=0;
    bool buttons=false,modified=false;
    std::vector<int> rest;
    int measured_axis=-1,left=0;
    std::string note;
    bool warning=false;
    std::size_t total() const;
    std::size_t top() const;
    const input::Port* current() const;
    const input::Device* mapping() const;
    void select(int);
    void device(int);
    void message(std::string text,bool error=false);
    void cancel();
    void page(bool keys);
    void confirm();
    void bind(input::Binding);
    void bind(SDL_Scancode,int modifiers);
    void clear();
    void adjust(bool curve,int direction);
    bool apply(bool save);
    void import_keyboard();
    bool key(SDL_Scancode);
    bool click(float x,float y);
public:
    explicit DeviceSetup(const MenuContext& context,input::Devices& d,bool keyboard=false);
    void disconnected();
    // Return true to close and return to the current journey.
    bool event(const SDL_Event&,SDL_Window*);
    void draw(render::Frame&) const;
};
} // namespace openbus::app
