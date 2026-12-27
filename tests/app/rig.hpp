#pragma once

#include "app/input.hpp"
#include "app/journey.hpp"
#include <algorithm>

#include <fstream>
#include <iostream>

namespace openbus::test {
using namespace openbus;
using namespace openbus::app;
using Button=SDL_Scancode;
namespace fs=std::filesystem;
inline void check(bool ok,const std::string& reason) {
    if(!ok) throw std::runtime_error(reason);
}

struct Rig {
    Journey run;
    Session& sim;
    Presentation scene;
    Interface ui;
    Input input;
    Rig(Options options,SDL_Window* window):
        run(std::move(options)),sim(run.sim),scene(sim),ui(sim),input(sim,scene,ui,window) {}
    void key(Button code,bool down=true) {
        SDL_Event e{};
        e.type=down?SDL_EVENT_KEY_DOWN:SDL_EVENT_KEY_UP;
        e.key.down=down;
        e.key.scancode=code;
        input.event(e);
    }
    void click(float x,float y) {
        SDL_Event e{};
        e.type=SDL_EVENT_MOUSE_BUTTON_DOWN;
        e.button.button=SDL_BUTTON_LEFT;
        e.button.x=x;
        e.button.y=y;
        input.event(e);
        e.type=SDL_EVENT_MOUSE_BUTTON_UP;
        input.event(e);
    }
    void advance(int ticks,vehicle::Controls axes={}) {
        for(int i=0;i<ticks;++i) if(!ui.frozen()) run.step(ui.autodrive,axes);
    }
    render::Frame draw(int width=1152,int height=675) {
        auto frame=scene.build(width,height);
        ui.draw(frame,sim,scene);
        return frame;
    }
};
void verify_hardware(Options,SDL_Window*,const fs::path&);
} // namespace openbus::test
