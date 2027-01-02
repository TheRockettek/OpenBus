#pragma once

#include "options.hpp"
#include "map_audit.hpp"

#include <future>
#include <atomic>
#include "render/frame.hpp"

namespace openbus::app {

// Standalone launch screen. Rendering and picking share client coordinates,
// including letterboxing, before a session exists.
class StartScreen {
public:
    enum class Action {None,Open,Service,Scenarios,Conditions,Lessons,Drivers,NewDriver,Settings,MapEditor,Quit};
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
    void scroll(int, std::string_view message = {});
    Action activate();
    Mode mode() const {return choice;}
    std::size_t map() const {return map_index;}
    fs::path situation() const;
    bool manual_time() const {return date_edit;}
    void draw(render::Frame&,const Options&,const std::string& message) const;
    void set_driver(const Options&);
    void inventory();
    bool audit_pending() const { return audit_job.valid(); }
    bool audit_open() const { return audit_visible; }
private:
    enum class Control {Start,Tutorials,Options,Quit,Map,Audit,MapEditor,Latest,Fresh,Saved,Situations,Driver,Personnel,Create,Date,UseDate,Count};
    enum class Drop {None,Map};
    struct File {
        fs::path path;
        std::string name,description,map;
        std::chrono::year_month_day date{};
        float time{};
    };
    const Content& content;
    const std::vector<std::string>& maps;
    fs::path portrait,picture;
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
    bool audit_visible=false;
    struct AuditStatus {
        std::atomic<AuditPhase> phase{AuditPhase::Map};
        std::atomic<std::size_t> checked{0};
    };
    std::shared_ptr<AuditStatus> audit_status;
    mutable std::future<MapAudit> audit_job;
    mutable std::optional<MapAudit> audit_result;
    mutable std::vector<std::pair<std::string, bool>> audit_lines;
    std::size_t audit_top=0;
    void begin_audit();
    void draw_audit(render::Frame&) const;
    void audit_scroll(int);
    const File* current() const;
    void set_mode(Mode);
    void select_file(std::size_t);
};
} // namespace openbus::app
