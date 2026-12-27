#pragma once

#include "session.hpp"
#include "render/frame.hpp"

namespace openbus::app {

class MaintenancePanel {
public:
    enum class Key {Up,Down,Tab,Accept,Cancel};
    bool open() const {return visible;}
    void show();
    void close() {visible=false;}
    void action(Session&,Key);
    void pointer(Session&,float x,float y,bool down);
    void draw(render::Frame&,const Session&) const;
private:
    bool visible=false,tests=false,confirm=false;
    int selected=0;
    std::string status;
    void choose(int row);
    void activate(Session&);
};
} // namespace openbus::app
