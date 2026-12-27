#pragma once

#include "driver_cards.hpp"
#include "render/frame.hpp"
#include "menu_context.hpp"

namespace openbus::app {
class Session;

class DriverPanel {
public:
    enum class Key { Up,Down,Left,Right,Prev,Next,Tab,New,Edit,Archive,Backspace,Clear,Refresh,Apply,Cancel };
    void show(const MenuContext&);
    void close();
    bool open() const {return active;}
    bool typing() const {return edit && field<2;}
    bool editing() const {return edit;}
    bool staged() const {return next.has_value();}
    void apply_next(Options&) const;
    void text(std::string_view);
    void picture(const fs::path&);
    void error(std::string message);
    void action(const MenuContext&,Key);
    void point(const MenuContext&,float x,float y,int w,int h);
    void draw(render::Frame&,const MenuContext&) const;
private:
    enum class Kind { Local,Card,Original };
    struct Entry {
        Kind kind;
        std::string id,name;
        bool archived=false;
    };
    struct Selection {
        std::shared_ptr<const DriverCard> card;
        std::string driver;
        fs::path book;
    };
    bool active=false,edit=false,history=false,replace=false,confirm=false,archive=false,available=false;
    std::size_t cursor=0,field=0,page=0;
    std::string status;
    std::vector<Entry> entries;
    std::optional<Selection> next;
    DriverCard current,draft;
    std::optional<driver::Original> source;
    driver::Book book;
    driver::Totals totals;
    std::size_t first() const;
    void select(const MenuContext&,std::size_t index);
    void choose(const MenuContext&);
    void begin(const MenuContext&,bool create);
    void adjust_marker(bool forward);
};
} // namespace openbus::app
