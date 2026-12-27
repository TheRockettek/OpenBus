#pragma once

#include "preferences.hpp"
#include "session.hpp"
#include "render/frame.hpp"

namespace openbus::app {
class SettingsPanel {
    Preferences draft;
    std::optional<Preferences> next;
    int page=1;
    std::vector<fs::path> files;
    std::vector<const Preference*> rows;
    std::string status;
    int selected{},profile{};
    bool visible=false;
    void select(int);
    void load(const Session&,int);
public:
    enum class Key { Up,Down,Left,Right,Next,Previous,Defaults,Load,Save,PrevPreset,NextPreset,Accept,Cancel };
    bool open() const {return visible;}
    void close(){visible=false;}
    void show(const Session&);
    void action(Session&,Key);
    void apply_next(Options&) const;
    void draw(render::Frame&,const Session&) const;
    void pointer(Session&,float x,float y,int width,int height,bool down);
};
} // namespace openbus::app
