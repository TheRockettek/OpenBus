#pragma once

#include "render/frame.hpp"

namespace openbus::app {
class Session;
struct Interface;
struct MenuIcons;

// Logical operations are shared by search results, pointer hits and the
// controller. The SDL layer only interprets the operation after the menu closes.
enum class MenuAction {
    None,Close,NewService,RemoveBus,Duties,Drivers,Save,Load,Pause,PauseMenu,
    Timetable,Destination,Terminal,Sales,Report,Autodrive,Lesson,
    Doors,Climate,Workshop,Equipment,Coupling,Mouse,
    Cab,Passenger,Exterior,Map,Free,PrevView,NextView,Recenter,
    Daytime,Weather,Labels,Places,Shadows,Mirrors,RouteMarkers,Hud,
    Settings,Inputs,Help,Fullscreen,Performance,Chart,Inspector,
    FindObject,Place
};
struct MapText {
    struct Match {
        Point3 position;
        std::string object;
        int x{},z{};
        std::uint32_t id{};
    };
    std::string text;
    std::vector<Match> matches;
};
std::vector<MapText> map_text(const Session&);

class CommandMenu {
public:
    enum class Key {List,Up,Down,Left,Right,First,Last,Prev,Next,Back,Clear,Erase,Accept,Cancel};
    enum class Pointer {Move,Press,Release};
    using Action=MenuAction;
    bool grid() const {return active && quick;}
    bool arrow(float x,float y,int width,int height) const;
    void draw_arrow(render::Frame&) const;
    bool open() const {return active;}
    bool from_pause() const {return original_menu;}
    bool confirming() const {return confirm;}
    bool labels() const {return page==Page::Labels;}
    bool places() const {return page==Page::Places;}
    std::size_t size() const {return grid()?15:rows.size();}
    std::size_t selection() const {return grid()?static_cast<std::size_t>(icon):cursor;}
    std::size_t index() const {return cursor<rows.size()?rows[cursor]:0;}
    std::size_t occurrence() const {return match;}
    const std::string& query() const {return search;}
    const MapText::Match* object() const;
    Action selected() const;
    bool enabled(Action,const Session&,const Interface&) const;
    void show(const Session&,const Interface&,bool label_page=false);
    void close();
    void text(std::string_view);
    Action action(const Session&,Key);
    Action point(const Session&,float x,float y,int width,int height,Pointer);
    void draw(render::Frame&,const Session&,const Interface&) const;
private:
    enum class Page {Commands,Labels,Places};
    bool active=false,original_menu=false,confirm=false;
    Page page=Page::Commands;
    std::shared_ptr<MenuIcons> artwork;
    bool quick=false,collapsed=false,highlight_icon=false;
    int icon=0,pressed=-1;
    void draw_grid(render::Frame&,const Session&,const Interface&) const;
    Action grid_action(const Session&,Key);
    Action grid_point(const Session&,float x,float y,int width,int height,Pointer);
    Action quick_command() const;
    std::size_t group=0,cursor=0,match=0,scroll=0;
    std::array<std::size_t,6> remembered{};
    std::string search;
    std::vector<std::string> keys, shortcut_labels;
    std::vector<std::size_t> rows;
    std::vector<MapText> texts;
    void rebuild(const Session&,Page);
    void filter();
    void select(std::size_t);
    void category(std::size_t);
    std::size_t first() const {return scroll;}
};
} // namespace openbus::app
