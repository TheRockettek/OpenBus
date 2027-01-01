#pragma once

#include "scheduled_traffic.hpp"
#include "render/frame.hpp"

namespace openbus::app {
class Session;
class Presentation;

// The search is a paused snapshot. A map-wide prediction may exist without
// a live traffic actor. Only live IDs may be handed to the camera.
class DutyPanel {
public:
    enum class Key {
        Up,Down,Left,Right,Home,End,Prev,Next,Earlier,Later,NextTrip,
        Refresh,Tab,Automatic,Vehicle,Load,Watch,Accept,Cancel
    };
    bool open() const {return active;}
    bool nearby() const {return live;}
    bool confirming() const {return confirm;}
    bool pending() const {return commit;}
    bool watching() const {return watch;}
    std::size_t size() const {return rows.size();}
    const Duty* selected() const {return cursor<rows.size()?&rows[cursor]:nullptr;}
    std::optional<std::size_t> relief() const {return stop;}
    void show(const Session&);
    void close();
    void error(std::string);
    void action(const Session&,Key);
    void point(const Session&,float x,float y,int w,int h);
    void draw(render::Frame&,const Session&,const Presentation&) const;
    void follow(Session&,Presentation&);
    std::optional<Options> apply(const Session&,const Presentation&);
private:
    bool active=false,live=false,confirm=false,commit=false,watch=false,automatic=false,source=false,estimate=false;
    float time=0;
    std::size_t cursor=0;
    std::optional<std::size_t> stop;
    std::vector<Duty> rows;
    std::string message;
    std::size_t first() const;
    void select(std::size_t);
    void move_call(int direction);
    Options search(const Session&) const;
    void refresh(const Session&,bool next=false);
};
} // namespace openbus::app
