#pragma once

#include <chrono>
#include "options.hpp"
#include "start_screen.hpp"
#include "assets/assets.hpp"
#include "navigation/catalog.hpp"
#include "render/frame.hpp"

namespace openbus::app {
std::vector<std::string> map_names(const Content&);
std::vector<std::string> bus_names(const Content&,bool drivers_only);
bool inspect_or_prepare(Options&);

class Session;
class Setup {
    struct Data;
    std::unique_ptr<Data> data;
public:
    Setup(const Content&,const Options&,bool has_journey=true);
    ~Setup();
    void page(int offset);
    void move(int offset);
    void tab(int offset);
    void digit(int value);
    void change(int offset);
    void vehicle(int offset);
    using Clock = std::chrono::steady_clock;
    void draw(render::Frame&, Clock::time_point now = Clock::now()) const;
    bool preview_animating() const;
    bool click(float x,float y,int width,int height);
    std::optional<Options> accept();
    void error(std::string message);
    void hover(float x,float y,int width,int height);
    void wheel(int offset);
    void zoom(float amount,float x,float y,int width,int height);
    void release_map();
    void scheduled_buses(const Session&);
    bool leave_page();
    bool home() const;
    bool audit_pending() const;
    bool preview_pending() const;
    StartScreen::Action requested();
    const std::string& selected_map() const;
    void driver(const Options&);
    void preferences(const Options&);
};
} // namespace openbus::app
