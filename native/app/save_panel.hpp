#pragma once

#include "save_slots.hpp"
#include "render/frame.hpp"

namespace openbus::app {
class Journey;
class Session;

Options resume_from(const Options&,const fs::path&,View view);

class SavePanel {
public:
    enum class Key { Up,Down,Previous,Next,First,Last,Switch,New,Refresh,Backspace,Accept,Cancel };
    void show(const Content&,bool save);
    void close();
    void error(std::string message);
    bool open() const {return active;}
    bool typing() const {return editing;}
    bool saving() const {return writing;}
    bool confirming() const {return confirm;}
    bool pending() const {return commit;}
    void action(const Content&,Key);
    void text(std::string_view);
    void point(const Content&,float x,float y,int w,int h);
    void draw(render::Frame&,const Session&) const;
    // Saves synchronously. For a load, validate the journal then hand its
    // candidate options to the same transactional swap as F10 and F12.
    std::optional<Options> apply(Journey&,View view);
private:
    bool active=false,writing=false,editing=false,confirm=false,commit=false;
    std::vector<SavePreview> slots;
    std::size_t cursor=0;
    std::string name,message;
    std::size_t count() const {return slots.size()+static_cast<std::size_t>(writing);}
    std::size_t first() const;
    const SavePreview* selected() const;
    void begin_name();
};

} // namespace openbus::app
