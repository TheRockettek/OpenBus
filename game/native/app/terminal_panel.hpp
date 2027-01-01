#pragma once

#include "session.hpp"
#include "render/frame.hpp"

namespace openbus::app {

// A live view of the vehicle script. Only actions reach Session. Text, focus
// and open/closed state are presentation details, independent of the journal.
class TerminalPanel {
    bool active=false;
    int row=0,column=3,page=0;
    std::size_t change_index=0;
    std::optional<std::size_t> route_hint;
    int last_press=-1,press_tick=-100;
    bool rejected=false;
    void press(Session&);
public:
    bool open() const {return active;}
    bool fares() const {return column>=4;}
    int fare_page() const {return page;}
    void close() {active=false;}
    void show() {active=true;}
    void move(int dx,int dy);
    void switch_side();
    void digit(Session&,unsigned);
    void key(Session&,std::string_view);
    void apply(Session& sim) {press(sim);}
    void pointer(Session&,float x,float y,bool click);
    void draw(render::Frame&,const Session&) const;
};
} // namespace openbus::app
