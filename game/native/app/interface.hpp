#pragma once

#include "presentation.hpp"
#include "control_hints.hpp"
#include "minimap.hpp"
#include "command_menu.hpp"
#include "input/mouse.hpp"
#include "lesson_panel.hpp"
#include "weather_panel.hpp"
#include "maintenance_panel.hpp"
#include "settings_panel.hpp"
#include "save_panel.hpp"
#include "driver_panel.hpp"
#include "duty_panel.hpp"
#include "inspector_panel.hpp"
#include "climate_panel.hpp"
#include "service_sheet.hpp"
#include "terminal_panel.hpp"

namespace openbus::app {

// Conventional limit signs use five-unit increments in the selected units.
long speed_limit_label(float display_speed);

// Top-row driving aids in the same logical units as Canvas.
struct DrivingHeader {
    static constexpr float top=18, route_width=382, status_width=240;
    float route_x{},status_x{},scale=1,y=top;
    static DrivingHeader fit(float width,float height,float route_height,float status_height,
                             std::span<const MirrorPanel> glass,bool center_badge=false,
                             float margin=22,float inset=top);
};

struct EngineReadings {
    std::string_view status;
    float delay{}, first_bar{-1}, second_bar{-1};
    static EngineReadings from(const Session&);
};

struct FrameHistory {
    std::array<float,120> elapsed{};
    std::size_t next{},count{};
    std::uint64_t previous{};
    bool visible=false;
    struct Summary { float median{}, p95{}, peak{}; };
    Summary summary() const;
    void observe(std::uint64_t now_ns);
    void draw(render::Frame&,const Session&) const;
};

struct Interface {
    ControlHints hints;
    FrameHistory timings;
    mutable Minimap minimap;
    input::MouseDrive mouse;
    bool camera_mode=false;
    bool remove_bus=false,continue_trip=false;
    bool menu=false,setup=false,help=false,stats=false,paused=false,quit=false,autodrive=false;
    bool configuring=false,equipment_help=false,new_game=false,aids=false;
    LessonPanel lesson;
    mutable WeatherPanel atmosphere;
    MaintenancePanel maintenance;
    SettingsPanel settings;
    SavePanel saves;
    DriverPanel drivers;
    DutyPanel duties;
    InspectorPanel inspector;
    CommandMenu commands;
    ServiceSheet sheet;
    ClimatePanel climate;
    TerminalPanel terminal;
    int selected=-1,menu_pressed=-1;
    std::size_t ticket=0,coin=0,coupling=0;
    float fps=0;
    render::Stats last;
    std::string hover,driver_status;
    explicit Interface(const Session&);
    bool live_panel() const {return climate.open() || terminal.open();}
    void close_panels() {climate.close();terminal.close();}
    bool modal() const {return commands.open() || menu || help || setup || configuring || inspector.open() || duties.open() || drivers.open() || saves.open() || settings.open() || maintenance.open() || atmosphere.open() || lesson.open() || sheet.open();}
    bool frozen() const {return camera_mode || paused || modal();}
    void activate_menu(Session&);
    void menu_release(Session&,float x,float y,int width,int height);
    void move(int offset);
    bool manual_sale(const Session&) const;
    void fare_control(Session&,int control);
    bool pointer(Session&,float x,float y,int width,int height,bool down);
    void draw(render::Frame&,const Session&,const Presentation&,bool external_debug=false) const;
};

render::Frame loading_screen(int width,int height,std::string_view label,float progress);

} // namespace openbus::app
