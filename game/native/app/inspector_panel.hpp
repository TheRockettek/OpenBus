#pragma once

#include "scene_report.hpp"

namespace openbus::app {

class InspectorPanel {
public:
    enum class Key { PrevTab,NextTab,Up,Down,First,Last,PrevPage,NextPage,Left,Right,Toggle,Reset,Refresh,Close };
    bool open() const {return active;}
    void show(TableId initial=TableId::Layers);
    void close();
    void sound(const audio::Stats& value) {mixer=value;}
    void action(Session&,Key);
    void point(Session&,float x,float y,int w,int h);
    void draw(render::Frame&,const Session&,const Presentation&) const;
    TableId table() const {return static_cast<TableId>(tab);}
private:
    bool active=false;
    std::size_t tab=0,cursor=0,field=0;
    std::optional<audio::Stats> mixer;
    // Rows may describe many thousands of placed props. Recompute only
    // on a tab switch, filter change or a requested refresh while paused.
    mutable bool stale=true;
    mutable SceneTable data;
    void select(std::size_t index);
    std::size_t row() const;
    std::size_t first() const;
};

} // namespace openbus::app
