#pragma once

#include "session.hpp"
#include "render/frame.hpp"

namespace openbus::app {

// Pure UI state. Opening either page freezes the simulation but only a
// confirmed sign change can write to the vehicle or the journey journal.
class ServiceSheet {
    Sheet mode=Sheet::None;
    std::size_t cursor=0,count=0;
    std::string line;
    bool typing=false;
    std::size_t first() const;
    void adjust_line(int direction);
    void confirm(Session&);
public:
    enum class Key { Prev,Next,PageUp,PageDown,First,Last,Less,More,Apply,Switch,Clear };
    bool open() const {return mode!=Sheet::None;}
    Sheet page() const {return mode;}
    void close() {mode=Sheet::None;}
    void show(const Session&,Sheet);
    void digit(unsigned);
    void action(Session&,Key);
    void pointer(Session&,float x,float y,bool click);
    void draw(render::Frame&,const Session&) const;
};

} // namespace openbus::app
