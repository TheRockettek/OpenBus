#pragma once

#include "view.hpp"
#include "preview.hpp"

#include <atomic>
#include <functional>
#include <thread>
#include <unordered_map>

namespace openbus::editor {
enum class Tool { Select, Place, Raise, Lower, Level, Smooth, Paint, Erase };
enum class Dialog { None, Assets, Text, Command, Help, Exit, Map, Tile, NewLayer, Layer, Textures,
                    Report, Search, Origin, Road, Bake, Crossing };

class Interface {
    struct Button {
        float x,y,w,h;
        std::function<void()> run;
        bool contains(Pixel p) const { return p.x >= x && p.x < x+w && p.y >= y && p.y < y+h; }
    };
    struct Move {
        Site site;
        detail::Scenery item;
        Centre anchor;
    };
    Controller& ctl;
    Workspace& work;
    DesktopOptions options;
    std::vector<Button> buttons;
    std::vector<fs::path> files;
    std::vector<std::string> names;
    std::vector<std::size_t> matches;
    std::size_t choice{};
    std::vector<std::string> records;
    std::string summary,action;
    std::size_t omitted{};
    void show_report(std::string_view command);
    void choose_record();
    void report_panel(render::Frame&);
    static bool reporting(std::string_view command);
    int label_slot{};
    std::string input;
    std::string message;
    struct Field { std::string label,value; };
    std::vector<Field> fields;
    std::size_t field{};
    Dialog browser_owner=Dialog::None;
    bool browsing_textures{}, road_picker{}, roads{}, junction{};
    bool handles{},generate{},level_crossing{};
    bool lane_mode{}, drawing_link{};
    std::map<world::LaneId,std::vector<world::Spline>> link_targets;
    Workspace::MotorGraph graph;
    std::map<world::LaneId,Pixel> markers;
    std::optional<world::LaneId> incoming;
    std::optional<TileId> graph_tile;
    std::size_t graph_revision{}, exit_page{};
    void open_lanes();
    void lane_overlay(render::Frame&);
    void lane_panel(render::Frame&);
    std::optional<world::LaneId> pick_lane(Pixel) const;
    void click_lane(Pixel,bool only);
    void toggle_exit(world::LaneId,bool only);
    void apply_lane(world::LaneSettings);
    struct Bend {
      world::Spline original;
      int grip{};
      Pixel press{};
      float lift{};
      std::optional<world::Spline> preview;
      std::size_t revision{};
      TileId tile;
    };
    std::optional<Bend> bend;
    void move_handle(Pixel);
    detail::Road draft;
    fs::path last_profile,last_junction;
    enum class Scope { Library, Map, Tile };
    Scope scope=Scope::Library;
    std::string folder;
    std::vector<std::pair<std::string,std::size_t>> folders;
    struct Scroll {
        std::size_t first{}, limit{};
        float x{}, y{}, width{}, height{}, thumb{};
        bool contains(Pixel p) const;
        void jump(float y,float offset);
    };
    Scroll folder_scroll, model_scroll;
    Scroll* scrolling{};
    float grab{};
    bool reveal_choice{};
    using Counts=std::unordered_map<std::string,std::size_t>;
    Counts tile_counts;
    struct MapUsage {
        Counts counts;
        std::size_t revision{}, total{}, skipped{};
        std::atomic_size_t done{};
        std::atomic_bool ready{};
        std::string error;
        std::jthread worker; // Join before destroying the published result.
    };
    std::unique_ptr<MapUsage> usage;
    bool pending{};
    void select_scope(Scope);
    void scan_map();
    void filter_assets();
    void scrollbar(render::Frame&,Scroll&,float x,float y,float width,float row,
                   std::size_t page,std::size_t count);
    static bool form(Dialog d) {return d==Dialog::Crossing || d==Dialog::Road || d==Dialog::Bake || d==Dialog::Map || d==Dialog::Tile || d==Dialog::Layer || d==Dialog::NewLayer || d==Dialog::Origin;}
    bool browsing() const {return dialog==Dialog::Assets || dialog==Dialog::Textures;}
    void start_form(Dialog);
    void focus_field(std::size_t);
    void apply_form();
    void edit_line(bool insert);
    bool failure{};
    Pixel pointer{-1,-1};
    std::optional<Point3> hit;
    std::optional<Move> drag;
    std::vector<Centre> stroke;
    std::optional<detail::Scenery> selection;
    std::optional<Site> inspected;
    std::size_t revision{};
    float radius=10, strength=.5f, level=0, smoothing=.6f, yaw=0, lift=0;
    bool over_ui{};
    int layer{};
    float opacity=1;
    void choose_layer(int delta);
    void inspect();
    void filter();
    Preview preview;
    render::Frame& gallery(int width,int height);
    void chrome(render::Frame&);
    void modal(render::Frame&);
    void save();
    void adjust_radius(int);
    void adjust_strength(int);
    void cancel_drag();
public:
    bool night() const { return ctl.night; }
    void toggle_projected() {execute(ctl.projected && work.projection()?"world-grid off":"world-grid on");}
    View view;
    Tool tool=Tool::Select;
    Dialog dialog=Dialog::None;
    bool running=true;
    explicit Interface(Controller&,DesktopOptions);
    render::Frame& frame(int width,int height,bool ctrl=false);
    void notify(std::string text, bool error=false);
    void pick_tool(Tool);
    void move(Pixel);
    void press(Pixel, bool sample=false, bool ctrl=false);
    void release(Pixel);
    void cancel_scroll() { scrolling=nullptr; bend.reset(); }
    void wheel(float delta, bool brush);
    void orbit(float dx,float dy);
    void dialog_open(Dialog);
    void text(std::string_view);
    void backspace(bool clear);
    void choose(int delta);
    void accept();
    void escape();
    void request_exit();
    void execute(std::string_view command);
    void turn(float angle);
    void elevate(float metres);
    void focus();
    void copy();
    void top();
    void store() { save(); }
    bool typing() const { return browsing() || form(dialog) || dialog==Dialog::Search || dialog==Dialog::Report ||
                                  dialog == Dialog::Command || dialog == Dialog::Text; }
};
} // namespace openbus::editor
