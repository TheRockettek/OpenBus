#pragma once

#include "session.hpp"
#include "control_hints.hpp"
#include "render/frame.hpp"

namespace openbus::app {

// The deck is ordinary content. Tracking an input gives feedback but never
// blocks the driver or executes a command found in a page.
class LessonPanel {
public:
    enum class Key {Previous,Next,First,Last,Up,Down,Practise,Picture};
    enum class Exercise {
        None,Pause,HUD,Map,Pan,Zoom,Centre,Exterior,Passenger,Cab,Next,Previous,
        Schedule,Ticket,Destination,Front,Lights,Wiper
    };
    explicit LessonPanel(const Session&);
    bool open() const {return visible;}
    bool available() const {return enabled;}
    void action(Session&,Key);
    void record(Exercise);
    bool pointer(Session&,float x,float y,float h,bool down);
    void draw(render::Frame&,const Session&,const ControlHints&) const;
private:
    bool enabled=false,visible=false,enlarge=false,observed=false;
    std::size_t index=0;
    int offset=0;
    Exercise exercise=Exercise::None;
    std::string help;
    std::vector<std::string> lines;
    void select(const Session&,std::size_t);
    int maximum() const;
};
} // namespace openbus::app
