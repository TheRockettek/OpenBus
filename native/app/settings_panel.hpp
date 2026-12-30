#pragma once

#include "preferences.hpp"
#include "session.hpp"
#include "render/frame.hpp"
#include "menu_context.hpp"
#include <utility>

namespace openbus::app {
class SettingsPanel {
    Preferences draft;
    std::optional<Preferences> next;
    SettingsTab page=SettingsTab::Graphics;
    std::vector<fs::path> files;
    std::vector<const Preference*> rows;
    std::string status;
    int selected{},profile{};
    bool visible=false, controls_requested=false;
    void select(SettingsTab);
    void load(const MenuContext&,int);
public:
    enum class Key { Up,Down,Left,Right,Next,Previous,Defaults,Load,Save,PrevPreset,NextPreset,Confirm,Accept,Cancel };
    bool open() const {return visible;}
    void close(){visible=false; controls_requested=false;}
    bool take_controls_request(){return std::exchange(controls_requested,false);}
    void show(const MenuContext&,SettingsTab tab=SettingsTab::Graphics);
    void action(const MenuContext&,Key);
    void apply_next(Options&) const;
    void draw(render::Frame&,const MenuContext&) const;
    void pointer(const MenuContext&,float x,float y,int width,int height,bool down);
};
} // namespace openbus::app
