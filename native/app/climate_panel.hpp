#pragma once

#include "session.hpp"
#include "render/frame.hpp"

namespace openbus::app {

// Presentation and focus only. The vehicle scripts own every knob and
// interlock. The panel never writes directly to vehicle variables.
class ClimatePanel {
    int selected=0,column=1,feedback_tick=-200;
    bool active=false,accepted=false,doors=false;
public:
    bool open() const {return active;}
    void show(bool entrances=false) {
        active=true;
        doors=entrances;
        selected=0;
        column=1;
        feedback_tick=-200;
    }
    void change_page() {show(!doors);}
    bool door_page() const {return doors;}
    void close() {active=false;}
    void move(int rows,int columns);
    void apply(Session&);
    void pointer(Session&,float x,float y,bool click);
    void draw(render::Frame&,const Session&) const;
    static bool shortcut(Session&,std::string_view);
};

} // namespace openbus::app
