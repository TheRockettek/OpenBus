#pragma once

#include "preferences.hpp"
#include "dialog.hpp"
#include "session.hpp"
#include "render/frame.hpp"
#include "menu_context.hpp"
#include "hud/editor.hpp"
#include <utility>

namespace openbus::app {
class SettingsPanel {
    Preferences draft;
    HudEditor overlay;

    std::optional<Preferences> next;
    SettingsTab page=SettingsTab::Graphics;
    std::vector<fs::path> files;
    struct Row {
        const Preference* field;
        dialog::Rect bounds;
        std::string_view heading;
    };
    std::vector<Row> rows;
    std::optional<std::size_t> dragging, hovered;
    struct Choice {
        std::vector<double> values;
        std::size_t cursor;
        dialog::Rect bounds;
    };
    std::optional<Choice> choice;
    void open_choice();
    void set_slider(std::size_t,float,const dialog::Layout&);
    std::string status;
    std::size_t advanced_row{};
    bool expanded=false;
    void expand_graphics(bool);
    int selected{},profile{}, manual_scale=100;
    mutable int auto_scale=100; // Last resolved percentage for keyboard input.
    bool visible=false, controls_requested=false, replace_name=false;
    void select(SettingsTab);
    void load(const MenuContext&,int);
public:
    enum class Key { EditOverlay,Up,Down,Left,Right,Next,Previous,Defaults,Load,Save,PrevPreset,NextPreset,Confirm,Accept,Cancel };
    bool open() const {return visible;}
    void open_editor(bool preview = false){overlay.open(preview);}
    bool editor() const {return visible && overlay.active();}
    bool editing_name() const {return visible && page==SettingsTab::Network && selected==1;}
    bool entering_text() const {return editing_name() || (editor() && overlay.entering_text());}
    void name_text(std::string_view);
    void select_name(){replace_name=true;}
    const Options* overlay_preview() const {
        return editor() && overlay.previewing() ? &draft.values : nullptr;
    }
    void editor_command(HudEditor::Command command){overlay.command(draft.values,command);}
    void editor_text(std::string_view s){overlay.text(draft.values,s);}
    void editor_motion(float x,float y,int w,int h){overlay.motion(draft.values,x,y,w,h);}
    void editor_move(int dx,int dy){overlay.move(draft.values,dx,dy);}
    void close(){visible=controls_requested=false; overlay.close();}
    bool take_controls_request(){return std::exchange(controls_requested,false);}
    void show(const MenuContext&,SettingsTab tab=SettingsTab::Graphics);
    void action(const MenuContext&,Key);
    void apply_next(Options&) const;
    void draw(render::Frame&,const MenuContext&) const;
    void motion(float x,float y,int width,int height);
    void release(){dragging.reset();}
    void pointer(const MenuContext&,float x,float y,int width,int height,bool down);
};
} // namespace openbus::app
