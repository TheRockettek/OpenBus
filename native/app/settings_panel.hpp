#pragma once

#include "preferences.hpp"
#include "session.hpp"
#include "render/frame.hpp"
#include "menu_context.hpp"
#include <utility>

namespace openbus::app {
class SettingsPanel {
    Preferences draft;
    bool editing=false, typing=false, dragging=false;
    std::size_t current=0, first=0;
    bool catalogue=false;
    float grab_x=0, grab_y=0;
    void draw_editor(render::Frame&,const MenuContext&) const;
    void editor_pointer(float,float,int,int,bool);
    void select_item(std::size_t);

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
    enum class Key { EditOverlay,Up,Down,Left,Right,Next,Previous,Defaults,Load,Save,PrevPreset,NextPreset,Confirm,Accept,Cancel };
    bool open() const {return visible;}
    void open_editor();
    bool editor() const {return visible && editing;}
    bool entering_text() const {return editor() && typing;}
    void editor_text(std::string_view);
    void editor_motion(float,float,int,int);
    void editor_move(int dx,int dy);
    void close(){visible=false; controls_requested=editing=typing=dragging=false;}
    bool take_controls_request(){return std::exchange(controls_requested,false);}
    void show(const MenuContext&,SettingsTab tab=SettingsTab::Graphics);
    void action(const MenuContext&,Key);
    void apply_next(Options&) const;
    void draw(render::Frame&,const MenuContext&) const;
    void pointer(const MenuContext&,float x,float y,int width,int height,bool down);
};
} // namespace openbus::app
