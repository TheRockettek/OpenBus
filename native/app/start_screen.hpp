#pragma once

#include "options.hpp"
#include "render/frame.hpp"

namespace openbus::app {

// Native rendering of the 1000 x 768 start form. Rendering and picking
// use the same uniformly scaled client coordinates, including letterboxing.
class StartScreen {
public:
    enum class Action {None,Open,Service,Scenarios,Conditions,Lessons,Drivers,NewDriver,Settings,Quit};
    enum class Mode {Last,Service,Situation};
    explicit StartScreen(const Content&,const std::vector<std::string>&,std::size_t,const Options&);
    void select(std::size_t);
    void move(int);
    void tab(int);
    void apply_date() {date_edit=true;}
    std::pair<std::chrono::year_month_day,float> displayed_time(const Options&) const;
    void change(int);
    bool click(float x,float y,int w,int h);
    void hover(float x,float y,int w,int h);
    bool back();
    void scroll(int);
    Action activate();
    Mode mode() const {return choice;}
    std::size_t map() const {return map_index;}
    fs::path situation() const;
    bool manual_time() const {return date_edit;}
    void draw(render::Frame&,const Options&,const std::string& message) const;
    void set_driver(const Options&);
    void inventory();
private:
    enum class Control {Start,Tutorials,Options,Quit,Map,Latest,Fresh,Saved,Situations,Driver,Personnel,Create,Date,UseDate,Count};
    enum class Drop {None,Map};
    struct File {
        fs::path path;
        std::string name,description,map;
        std::chrono::year_month_day date{};
        float time{};
    };
    const Content& content;
    const std::vector<std::string>& maps;
    fs::path logo,portrait,picture;
    std::shared_ptr<const Image> personal;
    std::string driver,language,description;
    std::vector<File> files;
    std::vector<std::size_t> on_map;
    std::optional<File> last;
    Control focus=Control::Start;
    Drop drop=Drop::None;
    Mode choice=Mode::Last;
    bool date_edit=false,scanned=false;
    std::size_t map_index=0,cursor=0,selected=0;
    std::size_t description_top=0,time_top=0;
    float mx=-1,my=-1;
    const File* current() const;
    void set_mode(Mode);
    void select_file(std::size_t);
};
} // namespace openbus::app
