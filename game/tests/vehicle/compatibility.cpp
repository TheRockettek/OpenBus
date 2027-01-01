#include "../platform_fixture.hpp"
#include "omsi.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace openbus;
namespace fs = std::filesystem;

void require(bool condition,std::string_view message) {
    if (!condition) throw std::runtime_error(std::string(message));
}

template <class Action>
void rejects(Action action,std::string_view word) {
    try { action(); }
    catch (const std::runtime_error& e) {
        if (std::string_view(e.what()).find(word)!=std::string_view::npos) return;
        throw;
    }
    throw std::runtime_error("expected rejection for "+std::string(word));
}

struct Fixture {
    fs::path base, folder, bus;
    explicit Fixture(const fs::path& root)
      : base(root/("fixture-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))),
        folder(base/"Vehicles/Fleet"), bus(folder/"vehicle.bus") {
        require(fs::create_directory(base),"fresh fixture");
        fs::create_directories(folder);
        fs::create_directories(base/"Scripts/AI");
        fs::create_directories(base/"Outside");
    }
    ~Fixture() {
        std::error_code ec;
        fs::remove_all(base,ec);
    }
    void put(const fs::path& path,std::string_view text) const {
        std::ofstream file(path);
        file<<text;
        require(bool(file),"could not write fixture");
    }
    void source(std::string_view text) const {
        put(bus,"[script]\n1\nscript.osc\n");
        put(folder/"Script.osc",text);
    }
    Program load(ScriptPolicy policy=ScriptPolicy::Installed) const {
        return Program::vehicle(bus,{},policy);
    }
    void strict_reject(std::string_view why) const {
        rejects([&]{load(ScriptPolicy::Strict);},why);
    }
};

void test(const fs::path& root) {
    Fixture f(root);
    f.source("{trigger:a} 6 {trigger:b} {trigger:c} 7 * {end}\n"
             "{frame} 0 {if} 1 {else} 2 {else} 3 {endif} {end}\n"
             "{init} 11 . \"it's valid\" $ (S.$.greeting) ' EOF");
    const auto p=f.load();
    require(p.notes.size()==6,"diagnostics for each permissive construct");
    Machine m;
    m.run(p,"init");
    require(m.stack[0]==11 && m.string_vars.at("greeting")==u"it's valid","isolated tokens");
    m.run(p,"trigger:a");
    require(m.stack[0]==42,"full shared body");
    m.push(3);
    m.run(p,"trigger:b");
    require(m.stack[0]==21,"suffix entry");
    m.push(4);
    m.run(p,"trigger:c");
    require(m.stack[0]==28,"alias entry");
    m.run(p,"frame");
    require(m.stack[0]==2,"reverse repeated else link");
    f.strict_reject("expected a number");
    f.source("{frame} 1 {if} 4 {else} 2 {else} 3 {endif} {end}");
    f.strict_reject("unmatched {else}");
    m.run(f.load(),"frame");
    require(m.stack[0]==4,"true branch unchanged");
    f.put(f.bus,"[script]\n2\nplayer.osc\nai.osc\n");
    f.put(f.folder/"player.osc","{init} 7 {end}\n{frame} 8 {end}\n{frame_ai} 9 {end}\n");
    f.put(f.folder/"ai.osc","{init} 17 {end}\n{frame} 18 {end}\n{frame_ai} 19 {end}\n");
    const auto ordered=f.load();
    require(ordered.notes.size()==3,"duplicate entry slots");
    m.run(ordered,"init"); m.run(ordered,"frame"); m.run(ordered,"frame_ai");
    require(m.stack[0]==9 && m.stack[1]==8 && m.stack[2]==7,"earliest entry slots");
    m.run(f.load(ScriptPolicy::Strict),"init");
    require(m.stack[0]==17,"strict entry replacement");
    const std::string boards="{frame} (M.L.runningboards_init) {end}\n"
        "{macro:enviro_init} 1 (S.L.visible_runningboards) {end}\n";
    f.source(boards);
    rejects([&]{m.run(f.load(),"frame");},"missing block");
    const auto london=boards+"{macro:mmc_dashscreenframe} 1 {end}\n";
    f.source(london);
    rejects([&]{m.run(f.load(ScriptPolicy::Strict),"frame");},"missing block");
    const auto patched=f.load();
    require(patched.scripts==1 && patched.notes.size()==1,"accessory diagnostic");
    m.run(patched,"macro:enviro_init");
    m.run(patched,"frame");
    require(m.locals.at("runningboards_ext_fit_visible")==1,"accessory ready to fit");
    m.run(patched,"trigger:runningboards_cab_fit");
    require(m.locals.at("runningboards_ext_fit_visible")==0 &&
            m.locals.at("runningboards_ext_unfit_visible")==1,"accessory fitted from cab");
    m.run(patched,"trigger:runningboards_ext_unfit");
    require(m.locals.at("runningboards_cab_fit_visible")==1,"accessory removed outside");
    f.source(london+"{macro:runningboards_init} 91 {end}\n");
    const auto original=f.load();
    m.run(original,"frame");
    require(original.notes.empty() && m.stack[0]==91,"preserve installed controller");
    // Matching trigger names alone never authorize a timer substitution.
    f.source("{frame} (M.L.ticketprinter_frame) (M.L.almex_frame) (M.L.wayfarer_frame) {end}\n"
             "{macro:ticketprinter_frame} \"12\" (S.$.ticketprinter_clock) {end}\n"
             "{macro:almex_frame} 4 (S.L.a90_ticketfeed) {end}\n"
             "{macro:wayfarer_frame} 6 (S.L.way150_ticketprintfeed) {end}\n"
             "{trigger:ticketprinter_button_enter} 4 (S.L.ticketprinter_ticket_selection) {end}\n"
             "{trigger:ticketprinter_getticket} 8 (S.L.giventicket) {end}\n");
    for (auto policy:{ScriptPolicy::Strict,ScriptPolicy::Installed}) {
        const auto unmodified=f.load(policy);
        Machine panel;
        panel.locals["ticketprinter_druckt"]=1;
        panel.system["timegap"]=2;
        panel.run(unmodified,"frame");
        require(unmodified.notes.empty() && panel.locals.at("a90_ticketfeed")==4 &&
                panel.locals.at("way150_ticketprintfeed")==6 && !panel.locals.contains("giventicket"),
                "preserve unrelated printer");
    }
    f.source("{frame} 1");
    f.strict_reject("missing {end}");
    f.source("{frame} \"a\" \"b\" $+(S.$.joined) 3 $=> {end}");
    f.strict_reject("expected a number");
    m.run(f.load(),"frame");
    require(m.string_vars.at("joined")==u"ab" && m.stack[0]==3,"joined operator and variable");
    // Installed cockpit switches can end with a dangling closing tag.
    // Both toggles must execute, without linking the orphan as a branch.
    f.source("{trigger:toggle} (L.L.switch) ! (S.L.switch) {endif} {end}\n"
             "{trigger:prefix} 1 (S.L.prefix) {trigger:next} 2 (S.L.next) {end}");
    const auto cockpit=f.load();
    Machine switches;
    switches.run(cockpit,"trigger:toggle");
    require(switches.locals.at("switch")==1,"unlinked endif preserves toggle");
    switches.run(cockpit,"trigger:toggle");
    require(switches.locals.at("switch")==0,"unlinked endif preserves release");
    switches.run(cockpit,"trigger:next");
    require(!switches.locals.contains("prefix") && switches.locals.at("next")==2,"suffix does not execute prefix");
    switches.run(cockpit,"trigger:prefix");
    require(switches.locals.at("prefix")==1 && switches.locals.at("next")==2,"prefix retains shared suffix");
    f.source("{macro:button} 0 {if} 4 {else} 7 {end}");
    f.strict_reject("unmatched {else}");
    m.run(f.load(),"macro:button");
    require(m.stack[0]==7,"named conditional ended by block");
    f.source("{macro:button} 1 {if} 2 {if} 4 {end}");
    rejects([&]{f.load();},"missing {endif}");
    rejects([]{Program::expression(".");},"expected a number");
    rejects([]{Program{}.add_script("{frame} $ {end}","source");},"expected a number");
    for (const auto& [bad,why] : std::initializer_list<std::pair<std::string_view,std::string_view>>{
            {"{frame} 5 {if} 2 {end}","missing {endif}"},
            {"{frame} {else} {end}","unmatched {else}"},
            {"{frame} \"bad {end}","unterminated string"},
            {"{frame} bad {end}","expected a number"}}) {
        f.source(bad);
        f.strict_reject(why);
        rejects([&]{f.load();},why);
    }
    std::string nested;
    for (int i=0;i<257;++i) nested+="{trigger:n}";
    f.source(nested+" 1 {end}");
    rejects([&]{f.load();},"alias count limit");
    f.source("{frame} 3 (F.L.z) {end}");
    f.put(f.bus,"[constfile]\n1\nconst.txt\n[script]\n1\nscript.osc\n");
    f.put(f.folder/"const.txt","[newcurve]\nz\n[pnt]\n0\n0\n[pnt]\n4\n8\n"
                               "[pnt]\n2\n10\n[pnt]\n6\n14\n");
    f.strict_reject("curve x values out of order");
    const auto curves=f.load();
    const auto& z=curves.curves.at("z");
    require(z.size()==4 && z[2].first==2,"source point order");
    require(interpolate(z,-1)==0 && interpolate(z,3)==6 && interpolate(z,4)==12 &&
            interpolate(z,7)==14,"linear scan and endpoints");
    m.run(curves,"frame");
    require(m.stack[0]==6 && curves.notes.size()==1,"script curve evaluation");
    f.put(f.folder/"const.txt","[const]\nlarge\n4e38\n");
    f.strict_reject("expected a number");
    require(f.load().constants.at("large")==std::numeric_limits<float>::max(),"finite constant saturation");
    f.put(f.folder/"const.txt","[const]\nlarge\ninf\n");
    rejects([&]{f.load();},"expected a number");

    f.put(f.bus,"[script]\n1\n..\\..\\sCripts\\ai\\MAIN.osc\n");
    f.put(f.base/"Scripts/AI/main.osc","{frame} 8 {end}");
    f.strict_reject("leaves vehicle library");
    m.run(f.load(),"frame");
    require(m.stack[0]==8,"installed shared AI script");
    f.put(f.base/"Outside/main.osc","{frame} 0 {end}");
    if (openbus::fixtures::symlink(f.base/"Outside",f.base/"Scripts/link",true)) {
        f.put(f.bus,"[script]\n1\n../../Scripts/link/main.osc\n");
        rejects([&]{f.load();},"unsafe shared script");
    }
    f.put(f.bus,"[script]\n1\n../../Outside/main.osc\n");
    rejects([&]{f.load();},"leaves vehicle library");
    f.put(f.bus,"[script]\n1\n../../Scripts/../Outside/main.osc\n");
    rejects([&]{f.load();},"leaves vehicle library");
    f.put(f.bus,"[script]\n1\nC:\\other.osc\n");
    rejects([&]{f.load();},"relative vehicle file");
    f.put(f.bus,"[scriptshare]\n");
    f.put(f.folder/"front.bus","[couple_back]\n../../Scripts/AI/main.osc\n");
    rejects([&]{Program::vehicle(f.bus,f.folder/"front.bus");},"leaves vehicle library");
    const auto front=f.folder/"front.bus", mid=f.folder/"middle.bus";
    f.put(front,"[couple_back]\nMiddle.bus\n[script]\n1\nplayer.osc\n");
    f.put(mid,"[scriptshare]\n[couple_back]\nvehicle.bus\n");
    m.run(Program::vehicle(f.bus,front),"init");
    require(m.stack[0]==7,"shared script reaches the original front");
    f.put(mid,"[couple_back]\nvehicle.bus\n");
    rejects([&]{Program::vehicle(f.bus,front);},"lacks [scriptshare]");
    f.put(mid,"[scriptshare]\n[couple_back]\nfront.bus\n");
    rejects([&]{Program::vehicle(f.bus,front);},"cyclic trailer link");
}
} // namespace

int main(int argc,char** argv) try {
    if (argc!=2) throw std::runtime_error("expected test output folder");
    test(argv[1]);
    std::cout<<"Strict and installed script policy checks passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
