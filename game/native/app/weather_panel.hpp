#pragma once

#include "session.hpp"
#include <future>
#include "render/frame.hpp"

namespace openbus::app {

// Work on a copy. Only Apply changes the active trip. Save/Recall operate
// on the external local .owt slot and never select an installed path.
class WeatherPanel {
public:
    enum class Key {Up,Down,Left,Right,Next,Previous,Apply,Cancel,Save,Recall,Fetch};
    bool open() const {return visible;}
    void show(const Session&,bool metar=false);
    void close() {visible=false;}
    void action(Session&,Key);
    void draw(render::Frame&,const Session&);
    bool search(char letter);
    bool loading() const { return pending.valid(); }
    void pointer(Session&,float x,float y,bool down);
    const Atmosphere& preview() const {return working;}
private:
    void adjust(const Session&,int direction);
    int page=0,row=0;
    std::size_t preset=0,station=0,nearest=0;
    bool expanded=false,discard=false;
    std::string prefix;
    std::future<Atmosphere> pending;
    void fetch();
    void poll();
    Atmosphere original,working;
    float clock=0;
    std::chrono::year_month_day date;
    std::vector<fs::path> presets;
    float wind_from=0;
    std::string feedback;
    bool visible=false;
};
} // namespace openbus::app
