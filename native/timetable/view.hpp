#pragma once
#include "commands.hpp"
#include "render/frame.hpp"

#include <deque>

namespace openbus::timetable {

enum class Page { Tours, Trips, Diagram, Checks, Tracks, Fleet };
enum class Dialog { None, Command, Save, Export, Diagram, Confirm, Help };
struct ViewOptions {
    fs::path file;
    Page page{};
    std::string reference;
    std::optional<Date> day;
    bool dirty=false;
};

// No renderer state, window or game session is required to edit a
// timetable. The desktop adapter forwards events in physical pixels.
class Workbench {
    using Index=std::size_t;
    struct Entry { Project project;std::uint64_t revision; };
    struct Button {
        float x{},y{},width{},height{};
        std::function<void()> run;
        bool contains(float px,float py) const {
            return x<=px && px<x+width && y<=py && py<y+height;
        }
    };
    Project draft;
    ViewOptions options;
    std::deque<Entry> past,future;
    std::uint64_t revision{},saved{},serial{};
    std::vector<Issue> issues;
    std::optional<Diagram> diagram;
    std::optional<TrackPreview> preview;
    std::optional<AiList> available;
    std::string preview_error;
    bool show_stops=false;
    std::string plot_error,status,title,hint,input;
    bool failed=false;
    Index caret=0,line=0,tour=0,trip=0,profile=0,row=0,side_first=0,first=0,track=0,group=0;
    int panel_rows=1,body_rows=1;
    float px=-1,py=-1,zoom=1,offset=0;
    std::vector<Button> buttons;
    render::Frame display;

    void normalize();
    void changed();
    void reset_plot();
    void ensure_plot();
    void slide(int);
    void button(float x,float y,float width,float height,std::string caption,
                std::function<void()> action,bool active=false,bool dark=false);
    void side();
    void tours();
    void trips();
    void tracks();
    void map_preview(float x,float y,float width,float height,std::optional<Index> highlight);
    void fleet();
    void plot();
    void diagnostics();
    void modal();
    void dialog_open(Dialog,std::string title,std::string hint,std::string value);
public:
    explicit Workbench(Project,ViewOptions = {});
    Dialog dialog=Dialog::None;
    bool running=true;
    const Project& project() const {return draft;}
    bool dirty() const {return revision!=saved;}
    bool typing() const;
    void notify(std::string text,bool error=false);
    void execute(std::string_view command);
    void undo(bool redo=false);
    void page(Page);
    void save();
    void escape();
    void quit();
    void help();
    void command(std::string value={});
    void text(std::string_view);
    void backspace(bool clear=false);
    void cursor(int amount);
    void accept();
    void move(float x,float y) {px=x;py=y;}
    void press(float x,float y);
    void wheel(int amount,bool shift=false);
    render::Frame& frame(int width,int height);
};

} // namespace openbus::timetable
