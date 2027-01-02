#include "../platform_fixture.hpp"
#include "platform/platform.hpp"
#include "app/camera.hpp"
#include "app/metar.hpp"
#include "app/hud/hud.hpp"
#include "platform/metar.hpp"
#include "input/mouse.hpp"
#include "app/displays.hpp"
#include "app/interface.hpp"
#include "app/canvas.hpp"
#include "app/fleet.hpp"
#include "app/multiplayer.hpp"
#include "app/body.hpp"
#include "assets/instruments.hpp"
#include "app/setup.hpp"
#include "app/journey.hpp"
#include "app/save_slots.hpp"
#include "app/map_audit.hpp"
#include "app/route_audit.hpp"
#include "app/settings_panel.hpp"
#include "app/driver_panel.hpp"
#include "app/preferences.hpp"
#include "app/pause.hpp"
#include "app/daytime.hpp"
#include "app/menu_icons.hpp"
#include "app/dialog.hpp"
#include "log.hpp"

#include <bit>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <sstream>
#include <thread>

namespace {
using namespace openbus;
using namespace openbus::app;
using namespace std::string_view_literals;
namespace fs=std::filesystem;

void check(bool condition,std::string_view where) {
    if(!condition) throw std::runtime_error(std::string(where));
}
template<class F>
void fails(F f,std::string_view where) {
    try {f();}
    catch(const std::exception&) {return;}
    throw std::runtime_error("expected error at "+std::string(where));
}
bool close(float a,float b) {return std::abs(a-b)<.0001f;}
bool close(Point3 a,Point3 b) {return length(a-b)<.0001f;}

struct Workspace {
    fs::path root;
    Workspace() {
        root=platform::temporary_directory(fs::temp_directory_path(), "omsi-host-test-");
    }
    ~Workspace() {std::error_code ec;fs::remove_all(root,ec);}
};

void logging() {
    Workspace w;
    const auto path=w.root/"diagnostic.log";
    {
        log::Sink sink;
        sink.set_level(log::Level::Debug);
        sink.open_file(path);
        sink.write(log::Level::Debug,"test","debug message");
        sink.write(log::Level::Info,"test","info message");
        sink.write(log::Level::Warn,"test","warn\nmessage");
        sink.write(log::Level::Error,"test","error message");
        sink.set_level(log::Level::Error);
        sink.write(log::Level::Info,"test","filtered");
    }
    std::ifstream file(path);
    std::string text((std::istreambuf_iterator<char>(file)),{});
    check(text.starts_with(log::signature) && text.contains("[DEBUG] [test] debug message") &&
          text.contains("[INFO] [test] info message") && text.contains("[WARN] [test] warn message") &&
          text.contains("[ERROR] [test] error message") && !text.contains("filtered"), "diagnostic severity and file sink");
    const auto unrelated=w.root/"unrelated.log";
    std::ofstream(unrelated)<<"unrelated data\n";
    fails([&]{ log::Sink sink; sink.open_file(unrelated); }, "protect unrelated log file");
}

void hanover_sign_layout() {
    Workspace w;
    fs::create_directories(w.root/"Model");
    fs::create_directories(w.root/"HANOVER_ORANGE_FULL");
    std::ofstream(w.root/"Model/vehicle.cfg")<<"fixture";
    const auto legacy=w.root/"Model/rollband.tga";
    const auto full=w.root/"HANOVER_ORANGE_FULL/route.tga";
    const auto texture=[](const fs::path& file,int width,int height,bool atlas) {
        std::array<unsigned char,18> header{};
        header[2]=2; header[12]=static_cast<unsigned char>(width);
        header[13]=static_cast<unsigned char>(width>>8);
        header[14]=static_cast<unsigned char>(height);
        header[15]=static_cast<unsigned char>(height>>8);
        header[16]=32; header[17]=0x28;
        std::vector<unsigned char> pixels(static_cast<std::size_t>(width)*static_cast<std::size_t>(height)*4);
        for(int y=0;y<height;++y) for(int x=0;x<width;++x) {
            const auto i=4*(static_cast<std::size_t>(y)*static_cast<std::size_t>(width)+static_cast<std::size_t>(x));
            pixels[i]=atlas && y>=256?255:0;
            pixels[i+1]=atlas && y>=128 && y<256?255:0;
            pixels[i+2]=atlas && y<128?255:0;
            pixels[i+3]=atlas && y>=256?128:255;
        }
        std::ofstream out(file,std::ios::binary);
        out.write(reinterpret_cast<const char*>(header.data()),header.size());
        out.write(reinterpret_cast<const char*>(pixels.data()),static_cast<std::streamsize>(pixels.size()));
    };
    texture(legacy,675,136,false);
    texture(full,512,512,true);
    Content content(w.root);
    assets::Library library(content);
    Displays displays(library);
    assets::ModelInfo model;
    model.source=w.root/"Model/vehicle.cfg";
    render::Draw draw;
    draw.overrides.resize(1);
    draw.bindings.emplace_back().texture_variable="rollband_tex_v";
    draw.bindings.front().v_offset=.125f;
    const std::unordered_map<std::string,Text> strings{{"rollband_tex_v",u"../HANOVER_ORANGE_FULL/route.tga"}};
    render::Frame frame;
    draw.overrides[0].texture=legacy;
    displays.apply(frame,draw,model,"legacy",strings);
    const auto image=frame.images.at(draw.material(0).texture);
    check(image->width==675 && image->height==136,"legacy sign atlas size");
    const auto rgba=[&](int x,int y) {
        const auto first=image->rgba.begin()+4*(y*image->width+x);
        return std::array<unsigned char,4>{*first,*(first+1),*(first+2),*(first+3)};
    };
    check(rgba(200,60)==std::array<unsigned char,4>{255,0,0,255},"front board samples full atlas first row");
    check(rgba(550,60)==std::array<unsigned char,4>{0,0,255,128},"number boards sample rear row and preserve alpha");
    check(rgba(420,60)==std::array<unsigned char,4>{0,0,0,255},"legacy panel margins are blank");
    check(draw.bindings.front().v_offset==.125f,"keep authored sign UV animation");
    draw.overrides[0].texture=legacy;
    displays.next_frame();
    displays.apply(frame,draw,model,"another-bus",strings);
    check(frame.images.at(draw.material(0).texture)==image,"share converted atlas across buses");
    draw.overrides[0].texture=full;
    displays.apply(frame,draw,model,"full",strings);
    check(draw.material(0).texture==content.require(full),"full-size native atlas remains authored");
}

void text_filtering() {
    const Workspace w;
    fs::create_directories(w.root/"Fonts");
    auto swatch=[&](const char* name,std::array<unsigned char,9> bgr) {
        std::array<unsigned char,27> tga{};
        tga[2]=2; tga[12]=3; tga[14]=1; tga[16]=24; tga[17]=0x20;
        std::copy(bgr.begin(),bgr.end(),tga.begin()+18);
        std::ofstream(w.root/"Fonts"/name,std::ios::binary)
            .write(reinterpret_cast<const char*>(tga.data()),tga.size());
    };
    swatch("Color.tga",{2,40,96,2,40,96,2,40,96});
    swatch("Alpha.tga",{0,0,255,0,0,0,0,0,128});
    std::ofstream(w.root/"Fonts"/"sample.oft")
        <<"[newfont]\nFixture\nColor.tga\nAlpha.tga\n1\n1\n[char]\nA\n0\n3\n0\n";
    const Content content(w.root);
    assets::Library lib(content);
    assets::TextTexture spec{"sign","Fixture",7,3,false,{210,300,-8}};
    const auto tint=text_image(lib,spec,u"A");
    spec.full_color=true;
    const auto color=text_image(lib,spec,u"A");
    spec.full_color=false;
    const auto blank=text_image(lib,spec,u"");
    auto scroll=spec;
    scroll.width=8904;
    scroll.height=97;
    const auto scrolling=text_image(lib,scroll,u"A");
    check(scrolling->width==8904 && scrolling->height==97 &&
          scrolling->rgba.size()==8904u*97u*4u &&
          scrolling->rgba[(48u*8904u+4450u)*4u+3u]==255,
          "wide iBus scrolling display retains authored dimensions");
    for(std::size_t i=0;i<tint->rgba.size();i+=4) {
        const int alpha=i==9*4?255:i==11*4?128:0;
        check(tint->rgba[i]==210 && tint->rgba[i+1]==255 && tint->rgba[i+2]==0 &&
              tint->rgba[i+3]==alpha,"uniform ink survives filtering across alpha edges");
        check(color->rgba[i]==(alpha?96:0) && color->rgba[i+1]==(alpha?40:0) &&
              color->rgba[i+2]==(alpha?2:0) && color->rgba[i+3]==alpha,"original OFT colors and holes");
        check(blank->rgba[i+3]==0,"empty display stays transparent");
    }
    assets::ModelInfo model;
    model.text_textures={spec};
    render::Draw draw;
    draw.overrides.resize(3);
    draw.bindings.resize(3);
    for(auto& binding:draw.bindings) binding.text_index=0;
    draw.bindings[1].transparency="mask.tga";
    draw.bindings[2].script_alpha_index=0;
    const std::array<std::shared_ptr<const Image>,1> script{blank};
    render::Frame f;
    Displays signs(lib);
    assets::ModelInfo invalid;
    invalid.source=w.root/"invalid.cfg";
    invalid.text_textures={spec};
    invalid.text_textures.front().width=0;
    render::Draw invalid_draw;
    invalid_draw.overrides.emplace_back().texture="authored.tga";
    invalid_draw.bindings.emplace_back().text_index=0;
    signs.apply(f,invalid_draw,invalid,"invalid",{{"sign",u"A"}});
    check(invalid_draw.material(0).texture=="authored.tga" && f.images.empty(),
          "invalid installed display retains authored material");
    render::Draw panel;
    auto glass=std::make_shared<Mesh>();
    glass->materials.emplace_back().texture="glass.tga";
    panel.mesh=glass;
    panel.bindings.emplace_back().script_alpha_index=0;
    signs.apply(f,panel,model,"glass",{},script);
    check(panel.overrides.empty() && panel.material(0).texture=="glass.tga" &&
          f.images.at(panel.bindings.front().transparency)==blank,
          "an alpha-only display keeps its original shared material");
    panel.bindings.front().script_index=0;
    signs.apply(f,panel,model,"glass",{},script);
    check(!panel.overrides.empty() && f.images.at(panel.material(0).texture)==blank &&
          glass->materials.front().texture=="glass.tga",
          "script albedo detaches the material without changing other instances");
    signs.apply(f,draw,model,"fixture",{{"sign",u"A"}},script);
    const auto albedo=f.images.at(draw.overrides[0].texture);
    const auto masked=f.images.at(draw.overrides[1].texture);
    check(albedo!=masked && albedo->rgba[0]==210 && masked->rgba[0]==0 &&
          masked->rgba[9*4]==210 && masked->rgba[9*4+3]==255 &&
          f.images.at(draw.overrides[2].texture)==masked && f.images.at(draw.bindings[2].transparency)==blank,
          "separate coverage masks keep vacant RGB black for both static and script maps");
    render::Draw free_texture;
    free_texture.bindings.emplace_back().texture_variable="display";
    free_texture.overrides.resize(1);
    model.source=w.root/"Fonts"/"sample.oft";
    for(auto file:{u"Color.tga",u"Alpha.tga",u"Color.tga",u"absent.tga"}) {
        free_texture.overrides.front().texture="default";
        signs.next_frame();
        signs.apply(f,free_texture,model,"dynamic",{{"display",file}});
        const auto expected=Text(file)==u"absent.tga" ? fs::path("default") : fs::path(file);
        check(free_texture.material(0).texture.filename()==expected,
              "animated free texture name and missing fallback");
    }
    free_texture.bindings.front().texture_variable.clear();
    free_texture.bindings.front().light_texture_variable="display";
    free_texture.overrides.front().texture="screen-artwork";
    signs.apply(f,free_texture,model,"backlight",{{"display",u"Color.tga"}});
    check(free_texture.material(0).texture=="screen-artwork" &&
          free_texture.bindings.front().light_map.filename()=="Color.tga",
          "free backlight texture preserves screen artwork");
    free_texture.bindings.front().light_texture_variable.clear();
    free_texture.bindings.front().texture_variable="display";
    fs::create_directories(w.root/"Other");
    std::ofstream(w.root/"Other"/"sign.cfg")<<"fixture";
    std::ofstream(w.root/"Other"/"Color.tga")<<"fixture";
    model.source=w.root/"Other"/"sign.cfg";
    signs.apply(f,free_texture,model,"dynamic",{{"display",u"Color.tga"}});
    check(free_texture.material(0).texture.parent_path().filename()=="Other",
          "same relative sign texture under a different model");
    const auto stacked=text_image(lib,spec,u"A@@A");
    check(stacked->rgba[2*4+3]==255 && stacked->rgba[9*4+3]==0 && stacked->rgba[16*4+3]==255,
          "empty line keeps height in the destination display");
    spec.width=11;
    spec.minimum_width=6;
    const auto fit=text_image(lib,spec,u"A");
    const auto taller=text_image(lib,spec,u"A@AA");
    const auto cropped=text_image(lib,spec,u"AAA");
    check(fit->width==6 && fit->rgba.size()==72 && fit->rgba[(6+1)*4+3]==255 &&
          taller->width==8 && taller->rgba.size()==96 && taller->rgba[(8+4)*4+3]==255 &&
          cropped->width==11 && cropped->rgba.size()==132 && cropped->rgba[(11+10)*4+3]==128,
          "procedural signs size to widest row within declared limits");
}

void map_asset_audit() {
    Workspace w;
    const auto write = [&](const fs::path& path, std::string_view data) {
        fs::create_directories((w.root/path).parent_path());
        std::ofstream(w.root/path) << data;
    };
    const fs::path map="maps/Audit";
    write(map/"global.cfg", "[map]\n0\n0\ntile.map\n");
    write(map/"tile.map", "[version]\n14\n[object]\n0\nSceneryobjects\\test.sco\n"
         "[object]\n0\nsceneryobjects/test.sco\n[spline]\n0\nSplines/missing.sli\n");
    write("Sceneryobjects/test.sco", "[script]\n1\nscript.osc\n[mesh]\nmissing.o3d\n[mesh]\nmesh.x\n");
    write("Sceneryobjects/Model/mesh.x", R"(xof 0302txt 0032
        Mesh Panel { 3; 0;0;0;, 1;0;0;, 0;1;0;; 1;3;0,1,2;;
            MeshMaterialList { 1;1;0;; { Side } }
        }
        Material Side { 1;1;1;1;; 8; 0;0;0;; 0;0;0;; TextureFilename {"absent.tga";} }
    )");
    write("Sceneryobjects/script.osc", "{init} unknown_operator {end}\n");
    write(map/"ailists.cfg", "[ailist]\n0\n0\n1\nVehicles/missing.bus\n"
          "[aigroup_2]\nNormalCars\n\nVehicles/missing.bus\t1\n[end]\n");
    write(map/"humans.txt", "Humans/missing.hum\n");
    write(map/"drivers.txt", "Humans/missing.hum\n");
    write(map/"Chrono/Event/tile.map", "[typ]\nSceneryobjects/chrono.sco\n");
    Content content(w.root);
    AuditPhase phase=AuditPhase::Map;
    std::size_t checked=0;
    const auto report=audit_map(content,w.root/map,[&](AuditPhase next,std::size_t total){
        check(next>=phase && total>=checked,"audit progress never regresses");
        phase=next;
        checked=total;
    });
    std::size_t expected=0;
    for(const auto& category:report.counts)
        expected+=category.total;
    check(phase==AuditPhase::Complete && checked==expected,
          "audit progress counts all unique references and completes");
    const auto count=[&](AuditKind kind){return report.counts[static_cast<std::size_t>(kind)];};
    check(count(AuditKind::Object).total==2 && count(AuditKind::Object).missing==1 &&
          count(AuditKind::Spline).missing==1 && count(AuditKind::Vehicle).total==1 &&
          count(AuditKind::Vehicle).missing==1 && count(AuditKind::Human).total==1 &&
          count(AuditKind::Human).missing==1 && count(AuditKind::Tile).missing==1 &&
          count(AuditKind::Dependency).total==4 && count(AuditKind::Dependency).missing==2,
          "audit counts unique authored references including Chrono and missing dependencies");
    check(std::ranges::any_of(report.warnings, [](const auto& warning){
        return warning.contains("script.osc") && warning.contains("unknown_operator");
    }), "audit detects invalid script keyword");
}

void startup_menu() {
    const Workspace w;
    const Workspace config;
    struct RestoreConfig {
        fs::path previous=platform::environment_path("XDG_CONFIG_HOME");
        ~RestoreConfig(){platform::set_environment("XDG_CONFIG_HOME",previous);}
    } restore;
    platform::set_environment("XDG_CONFIG_HOME",config.root);
    fs::create_directories(w.root/"maps/Grundorf");
    std::ofstream(w.root/"maps/Grundorf/global.cfg")<<"[name]\nGrundorf\n";
    const std::string missing_human =
        "Humans/very_long_folder_name_for_a_missing_asset/"
        "another_long_folder_name_for_a_missing_asset/"
        "a_third_long_folder_name_for_a_missing_asset/"
        "missing_driver_definition.hum";
    std::ofstream(w.root/"maps/Grundorf/humans.txt")<<missing_human<<"\n";
    Content content(w.root);
    Options options;
    options.menu=options.start_screen=true;
    std::ofstream(w.root/"maps/Grundorf/laststn.osn")<<"[map]\nmaps\\Grundorf\\global.cfg\n[time]\n1990\n1\n0\n0\n0\n[myvehicle]\n-1\n";
    const std::vector<std::string> start_maps{"Grundorf"};
    StartScreen errors(content,start_maps,0,options);
    const std::string error="First\nSecond\nThird\nFourth\nFifth\nScroll target";
    errors.hover(120,600,1000,768);
    errors.scroll(12,error);
    render::Frame scrolled;
    scrolled.width=1000;scrolled.height=768;
    errors.draw(scrolled,options,error);
    check(std::ranges::any_of(scrolled.ui.items,[](const auto &i){return i.text=="Scroll target";}),
          "startup scroll measures error text");
    fs::create_directories(w.root/"maps/Second Map");
    std::ofstream(w.root/"maps/Second Map/global.cfg")<<"[name]\nSecond Map\n";
    Setup chooser(content,options,false);
    render::Frame frame;
    frame.width=1000;frame.height=768;
    chooser.draw(frame);
    check(chooser.home() && !frame.ui.items.empty() && frame.draws.empty(),
          "startup menu works without vehicles or simulation tiles");
    const auto locate=[](const render::Frame& f,std::string_view title) {
        const auto item=std::ranges::find(f.ui.items,title,&render::Overlay::Item::text);
        check(item!=f.ui.items.end(),"visible menu label");
        return std::pair{item->x+item->w*.5f,item->y+item->h*.5f};
    };
    for (const auto& [width,height]:{std::pair{480,270},{1000,768},{1366,768},{3840,2160}}) {
        render::Frame f;
        f.width=width; f.height=height;
        chooser.draw(f);
        const auto [x,y]=locate(f,"Settings");
        check(chooser.click(x,y,width,height),"settings target at drawn position");
        chooser.accept();
        check(chooser.requested()==StartScreen::Action::Settings,"start screen action");
        const auto [mx,my]=locate(f,"Grundorf");
        check(!chooser.click(mx,my,width,height) && chooser.leave_page(),"map dropdown at drawn position");
        locate(f,"Choose service");
        locate(f,"Resume last journey on this map");
        check(std::ranges::none_of(f.ui.items,[](const auto &item){return item.text=="Load a saved situation";}),
              "hide unavailable situations");
        locate(f,"Check map assets");
        const auto [ex,ey]=locate(f,"Map editor");
        check(chooser.click(ex,ey,width,height) && !chooser.accept() &&
              chooser.requested()==StartScreen::Action::MapEditor &&
              chooser.selected_map()=="Grundorf" && chooser.home(),
              "map editor targets the selected map without starting a journey");
        locate(f,"Map preview unavailable");
    }
    {
        Setup keyboard(content,options,false);
        const auto [x,y]=locate(frame,"Grundorf");
        keyboard.click(x,y,frame.width,frame.height);
        keyboard.move(1);
        keyboard.accept();
        keyboard.tab(6);
        check(!keyboard.accept() && keyboard.requested()==StartScreen::Action::MapEditor &&
              keyboard.selected_map()=="Second Map","keyboard editor uses the updated selection");
    }
    {
        render::Frame audit_frame;
        audit_frame.width=1000; audit_frame.height=768;
        chooser.draw(audit_frame);
        const auto [x,y]=locate(audit_frame,"Check map assets");
        check(chooser.click(x,y,1000,768),"audit button target");
        check(!chooser.accept(),"audit does not launch a journey");
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        do {
            audit_frame.ui.items.clear();
            chooser.draw(audit_frame);
            if (!chooser.audit_pending()) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        } while (std::chrono::steady_clock::now()<deadline);
        check(!chooser.audit_pending(),"audit worker publishes results");
        locate(audit_frame,"Map asset check");
        locate(audit_frame,"Close");
        const auto report=audit_map(content,w.root/"maps/Grundorf");
        check(report.missing.size()==1,"long missing path fixture");
        const auto first=std::ranges::find_if(audit_frame.ui.items,[](const auto& item){
            return item.text.starts_with("Missing | ");
        });
        check(first!=audit_frame.ui.items.end() && first->text.size()>100,
              "audit wraps long paths across the full report width");
        std::string rendered;
        for(auto row=first;row!=audit_frame.ui.items.end() && row->color==theme::warning &&
            row->kind==render::Overlay::Kind::Text;++row)
            rendered+=row->text;
        check(rendered=="Missing | "+report.missing.front(),
              "wrapped audit rows preserve the full diagnostic");
        check(chooser.leave_page() && chooser.home(),"audit returns to selected map");
    }
    fails([&]{chooser.page(1);},"service selection defers missing vehicle error");
    check(chooser.home(),"failed service selection retains start screen");
    DrivingReport report;
    report.preview(content,options);
    const auto temporal=Options::parse(std::array<std::string_view,4>{"--dlss","--fsr3","--xess","--frame-generation"});
    check(temporal.temporal_upscaler==3 && temporal.frame_generation==1,"temporal vendor choices are exclusive and frame generation is independent");
    const auto dlss_generation=Options::parse(std::array<std::string_view,3>{"--fsr3","--dlss-frame-generation","--motion-vectors"});
    check(dlss_generation.temporal_upscaler==2 && dlss_generation.frame_generation==2 && dlss_generation.motion_vectors,"DLSS frame generation and diagnostic preference parse");
    const Options vanilla;
    check(!vanilla.temporal_upscaler && !vanilla.frame_generation && !vanilla.motion_vectors,"temporal graphics are opt-in");
    auto graphics=Options::parse(std::array<std::string_view,7>{"--anisotropy","16","--render-scale","75","--ui-scale","125","--supersampling"});
    check(graphics.anisotropy==16 && graphics.render_scale==75 && graphics.ui_scale==125 && graphics.supersampling,
          "graphics option parsing");
    auto automatic=Options::parse(std::to_array<std::string_view>({"--ui-scale","auto"}));
    auto compact=Options::parse(std::to_array<std::string_view>({"--ui-scale","57"}));
    Preferences::current(compact).apply(automatic);
    check(!Options{}.ui_scale && !automatic.ui_scale && compact.ui_scale==57,
          "automatic UI scaling overrides a manual profile");
    fails([]{Options::parse(std::to_array<std::string_view>({"--ui-scale","49"}));},"UI scale below minimum");
    set_interface_scale(0);
    const float auto_hud=Canvas::factor(3840,2160,true);
    const dialog::Layout auto_panel(3840,2160,960,582);
    const float hud1440=Canvas::factor(2560,1440,true);
    const dialog::Layout panel1440(2560,1440,960,582);
    set_interface_scale(75);
    check(hud1440==Canvas::factor(2560,1440,true) &&
          panel1440.scale==dialog::Layout(2560,1440,960,582).scale &&
          automatic_interface_scale(3440,1440)==75,"1440p Auto matches manual 75% including ultrawide");
    set_interface_scale(100);
    check(automatic_interface_scale(1280,720)==100 && automatic_interface_scale(1920,1080)==100 &&
          automatic_interface_scale(1920,1200)==90 && automatic_interface_scale(3840,2160)==50 &&
          automatic_interface_scale(7680,4320)==50 &&
          auto_hud<Canvas::factor(3840,2160,true) && auto_panel.scale<dialog::Layout(3840,2160,960,582).scale,
          "automatic HUD and menu scale responds to drawable size");
    const dialog::Layout normal(1920,1080,960,582);
    set_interface_scale(75);
    const dialog::Layout smaller(1920,1080,960,582);
    set_interface_scale(150);
    const dialog::Layout larger(1920,1080,960,582);
    const float enlarged_hud=Canvas::factor(1920,1080,true);
    set_interface_scale(100);
    check(enlarged_hud > Canvas::factor(1920,1080,true), "anchored driving HUD can grow");
    check(smaller.scale<normal.scale && larger.scale>normal.scale && larger.left(960)<=1920,
          "interface scale honors drawable fit");
    SettingsPanel settings;
    MenuContext context(content,options,report);
    check(options.share_drive() && options.remote_buses && options.player_name=="Driver" &&
          options.multiplayer=="https://minimap.openbus.gg","online defaults");
    settings.show(context,SettingsTab::Network);
    settings.action(context,SettingsPanel::Key::Right);
    settings.action(context,SettingsPanel::Key::Down);
    settings.name_text("Maya B\xC3\xA9");
    settings.name_text("\b");
    settings.action(context,SettingsPanel::Key::Down);
    settings.action(context,SettingsPanel::Key::Right);
    settings.action(context,SettingsPanel::Key::Accept);
    Options restored_network;
    check(!resolve_preferences(content,restored_network) && !restored_network.online &&
          !options.share_drive() && !restored_network.remote_buses && restored_network.player_name=="Maya B",
          "offline mode and UTF-8 display name survive restart");
    auto local=Options::parse(std::to_array<std::string_view>(
        {"--multiplayer","http://127.0.0.1:8080","--player-name","Local","--remote-buses"}));
    check(!resolve_preferences(content,local) && local.share_drive() && local.remote_buses &&
          local.multiplayer=="http://127.0.0.1:8080" && local.player_name=="Local",
          "explicit multiplayer settings override saved values");
    settings.show(context,SettingsTab::Network);
    settings.action(context,SettingsPanel::Key::Left);
    settings.action(context,SettingsPanel::Key::Down);
    settings.name_text("\b");
    settings.action(context,SettingsPanel::Key::Accept);
    check(settings.open() && !options.online,"online requires a name");
    settings.name_text("Maya");
    settings.action(context,SettingsPanel::Key::Accept);
    check(!settings.open() && options.share_drive() && options.player_name=="Maya",
          "apply online mode");
    settings.show(context);
    const auto before=options.max_fps;
    settings.action(context,SettingsPanel::Key::Right);
    settings.action(context,SettingsPanel::Key::Down);
    settings.action(context,SettingsPanel::Key::Right);
    for(int row=0;row<5;++row) settings.action(context,SettingsPanel::Key::Down);
    settings.action(context,SettingsPanel::Key::Right);
    settings.action(context,SettingsPanel::Key::Accept);
    check(!settings.open() && options.max_fps!=before && options.range==1050 && !options.vsync,
          "startup live and deferred preferences apply without a journey");
    Options restarted;
    check(!resolve_preferences(content,restarted) && restarted.max_fps==options.max_fps &&
          restarted.range==options.range && !restarted.vsync,"accepted settings restore on subsequent interactive launch");
    settings.show(context,SettingsTab::Interface);
    settings.action(context,SettingsPanel::Key::EditOverlay);
    const dialog::Layout editor(1280,720,1140,624);
    const auto click_editor=[&](float x,float y,bool down=true) {
        settings.pointer(context,editor.left(x),editor.top(y),1280,720,down);
    };
    click_editor(85,213); // Minimap
    click_editor(1105,395); // Width +
    click_editor(967,424);  // Height -
    render::Frame dimensions;
    dimensions.width=1280; dimensions.height=720;
    settings.draw(dimensions,context);
    for (const auto* label:{"Width","Height","232","156"})
        check(std::ranges::any_of(dimensions.ui.items,[&](const auto& i){return i.text==label;}),
              "editor shows independent map dimensions");
    click_editor(604,28); // Empty
    click_editor(65,79); // Catalogue
    render::Frame catalogue;
    catalogue.width=1280; catalogue.height=720;
    settings.draw(catalogue,context);
    for(const auto& entry:hud_templates())
        check(std::ranges::any_of(catalogue.ui.items,[&](const auto& i){return i.text==entry.name;}),
              "all HUD instruments available in the editor");
    click_editor(63,100); // Next stop
    click_editor(764,425); // Clear
    settings.editor_text("Route ");
    click_editor(275,565); // line
    click_editor(1105,395);
    click_editor(1105,424);
    click_editor(895,145); // Top left
    click_editor(273,91);
    settings.editor_motion(editor.left(340),editor.top(160),1280,720);
    click_editor(340,160,false);
    click_editor(1050,595); // Done
    check(!settings.editor() && settings.open(),"return to settings draft");
    settings.action(context,SettingsPanel::Key::Accept);
    Options restored_hud;
    check(!resolve_preferences(content,restored_hud) && restored_hud.hud.size()==1 &&
          restored_hud.hud[0].width==208 && restored_hud.hud[0].height==40 &&
          restored_hud.hud[0].pattern=="Route {line}" && restored_hud.hud[0].free &&
          restored_hud.hud[0].x>150 && restored_hud.hud[0].y>150,
          "custom template, token picker and drag survive a settings restart");
    settings.show(context,SettingsTab::Interface);
    settings.action(context,SettingsPanel::Key::EditOverlay);
    click_editor(385,28);
    click_editor(1050,595);
    settings.action(context,SettingsPanel::Key::Cancel);
    check(options.hud==restored_hud.hud,"cancel discards layout draft");
    auto overridden=Options::parse(std::array<std::string_view,3>{"--max-fps","120","--vsync"});
    check(!resolve_preferences(content,overridden) && overridden.max_fps==120 &&
          overridden.range==options.range && overridden.vsync,"explicit CLI wins over saved profile");
    auto finite=Options::parse(std::array<std::string_view,2>{"--frames","1"});
    check(!resolve_preferences(content,finite) && finite.max_fps==before && finite.range==1000 && finite.vsync,
          "finite workloads retain reproducible defaults");
    settings.show(context);
    settings.action(context,SettingsPanel::Key::Right);
    settings.action(context,SettingsPanel::Key::Save);
    settings.action(context,SettingsPanel::Key::Cancel);
    Options saved_preview;
    check(!resolve_preferences(content,saved_preview) && saved_preview.max_fps!=options.max_fps,
          "explicitly saved preview survives cancellation and restart");
    for (const auto& [width,height]:{std::pair{480,270},{1152,675},{2560,1440}}) {
        settings.show(context);
        render::Frame f;
        f.width=width; f.height=height;
        const auto draw=[&] {
            f.ui.items.clear();
            settings.draw(f,context);
            for(const auto& op:f.ui.items) {
                const bool line=op.kind==render::Overlay::Kind::Line;
                const auto right=line ? op.w : op.x+op.w, bottom=line ? op.h : op.y+op.h;
                check(op.x>=0 && op.y>=0 && op.x<=static_cast<float>(width) && op.y<=static_cast<float>(height) &&
                      right>=0 && bottom>=0 && right<=static_cast<float>(width)+1 &&
                      bottom<=static_cast<float>(height)+1,"settings fit viewport");
            }
        };
        const auto click=[&](std::string_view title) {
            const auto [x,y]=locate(f,title);
            settings.pointer(context,x,y,width,height,true);
            draw();
        };
        draw();
        click("Network");
        click("Show online buses in 3D");
        click("Offline Mode");
        click("Display name");
        settings.name_text("Unsaved");
        draw();
        locate(f,"Unsaved|");
        click("Online Mode");
        click("Graphics");
        click("VSync");
        click("Interface");
        click("Interface scale");
        settings.action(context,SettingsPanel::Key::Confirm);
        draw();
        const dialog::Layout sizing(width,height,960,582);
        const auto [sx,sy]=locate(f,"Interface scale");
        settings.pointer(context,sizing.left(260),sy,width,height,true);
        settings.motion(0,sy,width,height);
        settings.release();
        settings.action(context,SettingsPanel::Key::Right);
        draw();
        locate(f,"51 %");
        settings.pointer(context,sizing.left(191),sy,width,height,true);
        draw();
        locate(f,std::to_string(automatic_interface_scale(width,height))+" %");
        settings.action(context,SettingsPanel::Key::Confirm);
        draw();
        locate(f,"51 %");
        click("Top-down roads");
        locate(f,"Baked");
        click("Graphics");
        const auto hidden=[&](std::string_view title) {
            return std::ranges::none_of(f.ui.items,[&](const auto& item){return item.text==title;});
        };
        check(hidden("Persistent draws") && hidden("Mirror hierarchy") && hidden("Motion vector debug") && hidden("Supersampling"),"advanced settings start collapsed");
        settings.action(context,SettingsPanel::Key::Up);
        settings.action(context,SettingsPanel::Key::Confirm);
        draw();
        locate(f,"Persistent draws");
        locate(f,"Motion vector debug");
        locate(f,"Supersampling");
        locate(f,"Mirror hierarchy");
        click("Scenery occlusion");
        locate(f,"Opaque walls");
        click("Advanced Graphics");
        check(hidden("Scenery occlusion"),"collapse hides performance controls");
        settings.action(context,SettingsPanel::Key::Right);
        draw();
        locate(f,"Opaque walls");
        settings.action(context,SettingsPanel::Key::Left);
        draw();
        check(hidden("Opaque walls"),"keyboard closes advanced graphics");
        click("Advanced Graphics");
        locate(f,"Opaque walls");
        click("Mirrors");
        locate(f,"Mirror distance");
        click("Maximum mirror resolution");
        locate(f,"1024 px");
        settings.action(context,SettingsPanel::Key::Cancel);
        draw();
        check(settings.open() && hidden("1024 px"),"cancel dismisses choices only");
        click("Maximum mirror resolution");
        click("512 px");
        locate(f,"512 px");
        click("Mirror update interval");
        settings.action(context,SettingsPanel::Key::Down);
        settings.action(context,SettingsPanel::Key::Confirm);
        draw();
        locate(f,"Every 3 frames");
        check(hidden("Mirror hierarchy"),"mirror optimization belongs to advanced graphics");
        click("Traffic");
        click("Car following");
        locate(f,"Vanilla");
        click("Sound");
        const auto [volume_x,volume_y]=locate(f,"Master volume");
        const dialog::Layout scale(width,height,960,582);
        settings.pointer(context,scale.left(300),volume_y,width,height,true);
        settings.motion(0,0,width,height);
        settings.release();
        settings.motion(volume_x,volume_y,width,height);
        draw();
        locate(f,"0 %");
        click("Controls");
        click("Enter    Edit keybindings and controllers");
        check(settings.take_controls_request() && settings.open(), "controls editor request preserves preferences draft");
        settings.action(context,SettingsPanel::Key::Confirm);
        check(settings.take_controls_request() && settings.open(), "keyboard opens controls editor");
        click("General");
        locate(f,"Start new buses");
        locate(f,"Automatic headlights");
        locate(f,"Use nearest METAR");
        // Count editable rows separately from the footer. The footer
        // repeats the selected label alongside current and default values.
        std::vector<std::string> labels;
        const dialog::Layout form(width,height,960,582);
        for (int page=0;page<=static_cast<int>(SettingsTab::Network);++page) {
            std::vector<std::pair<float,float>> row_positions;
            for (const auto& op:f.ui.items) {
                if (op.kind!=render::Overlay::Kind::Text ||
                    !form.inside({20,60,920,398},op.x,op.y)) continue;
                labels.push_back(op.text);
                if (std::ranges::find(preferences(),op.text,&Preference::label)!=preferences().end()) {
                    const auto position=std::pair{op.x,op.y};
                    check(std::ranges::find(row_positions,position)==row_positions.end(),
                          "settings labels must not share a row origin");
                    row_positions.push_back(position);
                }
            }
            settings.action(context,SettingsPanel::Key::Next);
            draw();
        }
        for (const auto& field:preferences())
            check(std::ranges::count(labels,field.label)==1,
                  "expected one editable row for "+std::string(field.label));
        click("Esc    Cancel");
        check(!settings.open() && options.adaptive_traffic && !options.baked_minimap &&
              options.player_name=="Maya" && options.online && !options.remote_buses,
              "do not publish cancelled choices");
    }
    settings.show(context);
    settings.action(context,SettingsPanel::Key::Up);
    settings.action(context,SettingsPanel::Key::Confirm);
    settings.action(context,SettingsPanel::Key::Down);
    settings.action(context,SettingsPanel::Key::Down);
    settings.action(context,SettingsPanel::Key::Right);
    settings.action(context,SettingsPanel::Key::Up);
    settings.action(context,SettingsPanel::Key::Up);
    settings.action(context,SettingsPanel::Key::Left);
    settings.action(context,SettingsPanel::Key::Accept);
    check(!settings.open() && !options.persistent_commands && options.mirror_hierarchy,
          "apply includes changes in collapsed advanced graphics");
    options.driver="Fixture driver";
    report.preview(content,options);
    DriverPanel drivers;
    drivers.show(context);
    drivers.action(context,DriverPanel::Key::Apply);
    drivers.action(context,DriverPanel::Key::Apply);
    check(!drivers.open() && options.driver.empty() && report.display_name=="Local driver",
          "startup driver selection applies without a journey");
    fs::create_directories(w.root/"Vehicles/Playable");
    fs::create_directories(w.root/"Vehicles/Cars");
    fs::create_directories(w.root/"Vehicles/City_KI");
    std::ofstream(w.root/"Vehicles/Playable/Driver.bus") << "[add_camera_driver]\n";
    std::ofstream(w.root/"Vehicles/Playable/ai_city.bus") << "[add_camera_driver]\n";
    std::ofstream(w.root/"Vehicles/City_KI/Bus.bus") << "[add_camera_driver]\n";
    std::ofstream(w.root/"Vehicles/Playable/City_AI_main.bus") << "[add_camera_driver]\n";
    std::ofstream(w.root/"Vehicles/Cars/OrdinaryName.bus") << "[mesh]\n";
    std::ofstream(w.root/"Vehicles/Playable/City (AI).bus") << "[add_camera_driver]\n";
    std::ofstream(w.root/"Vehicles/Playable/City.bus") << "[add_camera_driver]\n[friendlyname]\nCity\nM18 KI-Version\nWhite\n";
    std::ofstream(w.root/"Vehicles/Playable/Express.bus") << "[friendlyname]\nTransit_AI_1.3\nExpress\nBlue\n[add_camera_driver]\n";
    Content inventory(w.root);
    check(bus_names(inventory,true)==std::vector<std::string>{"Playable/Driver.bus"} &&
          bus_names(inventory,false).size()==8,"vehicle selector filters AI families and requires an authored driver camera");
    const auto map=platform::path("Mar\xc3\xa9 Bay");
    fs::create_directories(w.root/"maps"/map);
    std::ofstream(w.root/"maps"/map/"global.cfg") << "[name]\nMaré Bay\n";
    std::ofstream(w.root/"Vehicles/Playable"/platform::path("Mar\xc3\xa9" "Bay.hof"));
    Content names(w.root);
    const auto maps=map_names(names);
    check(std::ranges::find(maps,"Mar\xc3\xa9 Bay"sv)!=maps.end(),"UTF-8 map selector names");
    options.map="Mar\xc3\xa9 Bay";
    options.bus="Playable/Driver.bus";
    options.schedule="none";
    check(select(names,options).vehicle.depot.filename()==platform::path("Mar\xc3\xa9" "Bay.hof"),
          "unique compact map HOF name resolves automatically");
}

void setting_profiles() {
    const Workspace w;
    const auto game=w.root/"install";
    fs::create_directories(game/"option_presets");
    const auto saved=w.root/"settings.omsp";
    std::ofstream(game/"option_presets/City.oop")
        <<"[maxFPS]\r\n75\r\n[sound_vol_master]\r\n0.25\r\n[sound_scenery]\r\n"
          "[AIMaxCountRandom]\r\n120\r\n64\r\n0\r\n[AImaxCountScheduled]\r\n1000\r\n"
          "[performance_maxObjDist]\n99999\n[performance_reflTexSize]\n9\n[performance_realreflexions]\neconomy\n"
          "[performance_minObjSize]\n0.013\n[performance_minObjSizeRefl]\n0.046\n[maxcomplexity]\n2\n"
          "[smokesystems]\n1\n345\n1\n0\n[AIPassFactor]\n115\n[ticketselling]\n2\n"
          "[no_collision]\n[wear_lifespan]\n1\n[shadow_stencil]\noff\n"
          "[sound_doppler]\noff\n[texFilter]\n3\n16\n"
          "[last_driver]\nprivate label\n[radio]\nprivate location\n";
    std::ofstream(game/"options.cfg")<<"[maxFPS]\n30\n";
    Content content(game);
    check(installed_presets(content).size()==2,"installed preferences");
    auto profile=Preferences::preset(content,"city.oop");
    const auto& v=profile.values;
    check(profile.omitted==2 && v.cars==120 && v.walkers==64 && v.buses==100 && v.max_fps==75 &&
          v.ticket_mode==2 && v.passenger_factor==115 && v.wear_lifespan==1 && !v.collisions,"preset counts");
    check(!v.shadows && v.range==1200 && close(v.volume,.25f) && v.mirror_size==512 &&
          v.particle_limit==345 && close(v.min_object_size,.013f) && close(v.min_mirror_object_size,.046f) && v.max_complexity==2 && v.scenery_audio && !v.traffic_audio && v.mirror_interval==2,"preset display and audio");
    check(!v.sound_doppler && v.anisotropy==16, "OMSI Doppler and anisotropic filtering import");
    profile.save(content,saved);
    check(profile.encode().find("private")==std::string::npos,"stored personal data");
    for(const auto& s:profile.notes) check(s.find("private")==std::string::npos,"printed personal data");
    check(Preferences::read(saved).encode()==profile.encode(),"preferences round trip");
    check(!Options{}.auto_start_bus && Options{}.minimap_3d && Options{}.route_markers &&
          !Options{}.minimap_buildings && !Options{}.baked_minimap && Options{}.batch_opaque_scenery &&
          !Options{}.static_occlusion && Options{}.mirror_range==500 && Options{}.mirror_size==512,
          "new buses, minimap and batched renderer defaults");
    auto aids = Options::parse(std::array<std::string_view,10>{
        "--auto-start-bus","--minimap-3d","--minimap-buildings","--baked-minimap","--batch-opaque-scenery",
        "--traffic-model","adaptive","--mirror-range","350","--static-occlusion"});
    HudItem custom{"label",8};
    custom.pattern="Next \"{stop}\"   {time} {delay}";
    const std::array<MirrorPanel,1> mirror{{{.8f,.7f,1,1}}};
    const auto normal=hud_bounds(aids,custom,3840,1080);
    check(close(normal.x+normal.w,3808) && close(normal.y+normal.h,1048),"HUD physical padding at 32:9");
    const auto moved=hud_bounds(aids,custom,3840,1080,mirror);
    check(moved.x+ moved.w<=3072 || moved.y+moved.h<=756,"overlay avoids mirror");
    aids.hud_avoid_mirrors=false;
    check(close(hud_bounds(aids,custom,3840,1080,mirror).x,normal.x),"fixed layout ignores mirrors");
    aids.hud_padding_x=300;
    for (int anchor=0;anchor<9;++anchor) {
        custom.anchor=anchor;
        const auto b=hud_bounds(aids,custom,3840,1080);
        check(close(b.x,anchor%3==0?300.f:anchor%3==1?(3840-b.w)/2:3540-b.w) &&
              close(b.y,anchor/3==0?32.f:anchor/3==1?(1080-b.h)/2:1048-b.h),"nine HUD anchors");
    }
    custom.free=true; custom.x=45; custom.y=77;
    const auto pos=hud_bounds(aids,custom,3840,1080);
    check(close(pos.x,45) && close(pos.y,77),"free placement ignores padding");
    check(hud_delay(90)=="+1:30" && hud_delay(-61)=="-1:01" && hud_delay(0)=="+0:00","signed delay");
    auto& map_item=aids.hud.at(3);
    map_item.width=296;
    map_item.height=148;
    const auto wide_map=hud_bounds(aids,map_item,3840,1080);
    check(close(wide_map.w,2*wide_map.h) && close(wide_map.x+wide_map.w,3540) && close(wide_map.y+wide_map.h,1048),
          "rectangular map keeps aspect and bottom-right padding");
    const auto old_layout=w.root/"old-layout.omsp";
    const auto legacy_map="OMSI_NATIVE_SETTINGS 1\ndriving-aids 1\nhud-layout 1\nhud-item minimap 8 0 0 100 200 0 85 1 0 \"\"";
    std::ofstream(old_layout)<<legacy_map<<'\n';
    HudItem legacy_square{"minimap",8};
    check(legacy_square.width==224 && legacy_square.height==160,"new minimap starts landscape");
    legacy_square.width=legacy_square.height=176;
    check(Preferences::read(old_layout).values.hud.front()==legacy_square,
          "ignore old placeholder width and keep 176 square");
    for(const auto* bad:{" 119"," 721"," 157.5"," 130 extra"}) {
        std::ofstream(old_layout)<<legacy_map<<bad<<'\n';
        fails([&]{Preferences::read(old_layout);},"invalid minimap height");
    }
    aids.hud.push_back(custom);
    Preferences::current(aids).save(content,saved);
    const auto configured=Preferences::read(saved).values;
    check(configured.hud==aids.hud && configured.hud_padding_x==300 && !configured.hud_avoid_mirrors,"overlay preference roundtrip");
    check(configured.auto_start_bus && configured.minimap_3d &&
          configured.minimap_buildings && configured.baked_minimap && configured.batch_opaque_scenery &&
          configured.adaptive_traffic && configured.mirror_range==350 && configured.static_occlusion,
          "driving aid, scenery, mirror and traffic preferences round trip");
    using namespace std::chrono;
    const auto date=year{2026}/January/31;
    check(display_date(date)=="31 Jan 2026" && date_string(date)=="2026-01-31","presentation date");
    const auto now=sys_days(date)+hours(12);
    const std::string sample="2026/01/31 11:50\nEGLL 311150Z 27010KT 3000 -SN BKN020 M02/M03 Q1017";
    const auto metar=decode_metar("EGLL",sample,now);
    check(metar.temperature==-2 && metar.air.dewpoint==-3 && metar.air.visibility==3000 &&
          metar.air.pressure==1017 && metar.snow() && metar.rain>0 && metar.cloud>.7f &&
          std::abs(metar.speed()-5.14444f)<.001f,"METAR fields");
    const auto us=decode_metar("KJFK","2026/01/31 11:50\nKJFK 311150Z 17012G22KT 1 1/2SM +RA OVC005 10/08 A2992 RMK 1234",now);
    check(std::abs(us.air.visibility-2414.f)<1 && std::abs(us.air.pressure-1013.f)<1 &&
          us.rain>.8f && us.temperature==10,"METAR fractional miles and altimeter");
    fails([&]{decode_metar("KJFK",sample,now);},"station mismatch");
    fails([&]{decode_metar("EGLL",sample,now+days(31));},"old METAR");
    check(std::string_view(stations()[nearest_station(51.477,-.461)].code)=="EGLL","nearest station");
    const auto assists=Options::parse(std::to_array<std::string_view>({
        "--auto-metar","--auto-lights","--auto-indicators","--auto-heating","--auto-interior-lights","--auto-doors",
        "--tyre-response","65","--suspension-response","85","--passenger-balance","55","--junction-grades",
        "--auto-clearance"}));
    const auto vanilla=Preferences::current(Options{}).encode();
    check(!vanilla.contains("\ntrains ") && !vanilla.contains("auto-clearance"),
          "omit retired train row and disabled clearance");
    std::ofstream(saved)<<vanilla<<"trains 8\n";
    check(Preferences::read(saved).encode()==vanilla,"ignore retired train cap on profile import");
    auto one_response=Options{};
    one_response.tyre_response=one_response.suspension_response=0;
    one_response.junction_grades=false;
    one_response.passenger_balance=75;
    const auto partial=Preferences::current(one_response).encode();
    check(partial.contains("passenger-balance 75\n") && partial.contains("tyre-response 0") &&
          partial.contains("suspension-response 0"),"save disabled handling options");
    Preferences::current(one_response).save(content,saved);
    auto reloaded=assists;
    Preferences::read(saved).apply(reloaded,false);
    check(!reloaded.tyre_response && !reloaded.suspension_response && reloaded.passenger_balance==75 &&
          !reloaded.junction_grades && !reloaded.auto_clearance,
          "explicit zero response keys restore Vanilla when switching profiles");
    Preferences::current(assists).save(content,saved);
    const auto enabled_assists=Preferences::read(saved);
    auto disabled_assists=Options::parse(std::to_array<std::string_view>({
        "--no-auto-metar","--no-auto-lights","--no-auto-indicators","--no-auto-heating","--no-auto-interior-lights","--no-auto-doors",
        "--tyre-response","0","--no-junction-grades","--no-auto-clearance"}));
    enabled_assists.apply(disabled_assists);
    check(Options{}.tyre_response==100 && Options{}.suspension_response==100 && Options{}.passenger_balance==100 &&
          enabled_assists.values.tyre_response==65 && disabled_assists.tyre_response==0 &&
          disabled_assists.passenger_balance==55 && enabled_assists.values.junction_grades &&
          Options{}.junction_grades && !disabled_assists.junction_grades &&
          !Options{}.auto_clearance && enabled_assists.values.auto_clearance &&
          !disabled_assists.auto_clearance && !assists.collisions && assists.needs_collision_index() &&
          disabled_assists.suspension_response==85,"independent driving response profile and overrides");
    for(auto field:{&Options::auto_metar,&Options::auto_lights,&Options::auto_indicators,&Options::auto_heating,&Options::auto_interior_lights,&Options::auto_doors,&Options::auto_clearance})
        check((Options{}.*field)==(field==&Options::auto_indicators) && enabled_assists.values.*field && !(disabled_assists.*field),
              "independent assists and CLI precedence");
    auto imperial=Options::parse(std::to_array<std::string_view>({"--speed-units","mph","--map-theme","oled"}));
    Preferences::current(imperial).save(content,saved);
    const auto speed_profile=Preferences::read(saved);
    auto metric=Options::parse(std::to_array<std::string_view>({"--speed-units","km/h","--map-theme","ui"}));
    speed_profile.apply(metric);
    check(Options{}.map_theme==0 && speed_profile.values.map_theme==2 && metric.map_theme==3,
          "map theme preference round trip and explicit override");
    check(Options{}.speed_units==0 && speed_profile.values.speed_units==1 && metric.speed_units==2,
          "speed unit preference round trip and explicit override");
    auto smooth=Options::parse(std::to_array<std::string_view>({"--camera-transition","400","--free-camera-speed","16","--no-player-driver"}));
    Preferences::current(smooth).save(content,saved);
    auto visible_driver=Options::parse(std::to_array<std::string_view>({"--player-driver"}));
    const auto driver_profile=Preferences::read(saved);
    driver_profile.apply(visible_driver);
    check(Options{}.player_driver && !driver_profile.values.player_driver && visible_driver.player_driver,
          "player driver defaults, persistence and explicit override");
    check(Options{}.free_camera_speed==9 && Preferences::read(saved).values.free_camera_speed==16,
          "free camera speed defaults and persistence");
    check(Options{}.camera_transition_ms==300 && Preferences::read(saved).values.camera_transition_ms==400,
          "interior camera transition is optional and persists");
    const auto map_options=Options::parse(std::to_array<std::string_view>({
        "--batch-opaque-scenery","--persistent-commands","--ordered-instances","--gpu-commands",
        "--spatial-culling","--mirror-hierarchy","--terrain-cache","--tile-lookahead","--traffic-bounds"}));
    Preferences::current(map_options).save(content,saved);
    const auto maps=Preferences::read(saved);
    auto unoptimized=Options::parse(std::to_array<std::string_view>({
        "--no-batch-opaque-scenery","--no-persistent-commands","--no-ordered-instances","--no-gpu-commands",
        "--no-spatial-culling","--no-mirror-hierarchy","--no-terrain-cache","--no-tile-lookahead","--no-traffic-bounds"}));
    maps.apply(unoptimized);
    Preferences::current(unoptimized).save(content,saved);
    Options restored;
    Preferences::read(saved).apply(restored);
    for(auto field : {&Options::batch_opaque_scenery,&Options::persistent_commands,&Options::mirror_hierarchy,
                      &Options::ordered_instances,&Options::gpu_commands,&Options::spatial_culling,
                      &Options::terrain_cache,&Options::tile_lookahead,&Options::traffic_bounds})
        check(Options{}.*field && maps.values.*field && !(unoptimized.*field) && !(restored.*field),
              "advanced graphics defaults respect explicit and saved opt-outs");
    const auto vanilla_effects=Options{}.graphics_effects();
    check(!vanilla_effects.hdr && !vanilla_effects.cascades && !vanilla_effects.smaa &&
          !vanilla_effects.screen_space() && vanilla_effects.auto_exposure==1 && vanilla_effects.bloom==0 &&
          vanilla_effects.wetness==0 && vanilla_effects.scattering==0 &&
          vanilla_effects.height_fog==0 && vanilla_effects.snow==0 && vanilla_effects.panini==0,
          "only automatic exposure starts at full strength");
    const auto enhanced=Options::parse(std::to_array<std::string_view>({
        "--hdr","--exposure","1.25","--bloom",".4","--surface-wetness",".5",
        "--scattering",".7","--height-fog",".2","--snow-effect",".8",
        "--smaa","--smaa-steps","24","--cascades","--taa",".85","--ao",".5",
        "--screen-wetness",".6","--gi",".3","--auto-exposure",".8","--panini",".7","--panini-squeeze",".8","--scenery-lod","2"}));
    Preferences::current(enhanced).save(content,saved);
    check(Preferences::read(saved).values.graphics_effects()==enhanced.graphics_effects(),
          "world enhancements preference round trip");
    const auto threshold=std::ranges::find(preferences(),"smaa-threshold"sv,&Preference::name);
    const auto bloom_strength=std::ranges::find(preferences(),"bloom"sv,&Preference::name);
    const auto lod_quality=std::ranges::find(preferences(),"scenery-lod"sv,&Preference::name);
    check(threshold->display(enhanced)=="0.100" && bloom_strength->display(enhanced)=="40 %" &&
          bloom_strength->display(Options{})=="Off" && lod_quality->display(enhanced)=="Balanced" &&
          lod_quality->display(Options{})=="Balanced","fine-grained graphics settings display");
    auto cadence=Options::parse(std::array<std::string_view,8>{
        "--ai-script-interval","3","--ai-script-near","35",
        "--scenery-script-interval","4","--scenery-script-near","80"});
    Preferences::current(cadence).save(content,saved);
    const auto decoded=Preferences::read(saved).values;
    check(decoded.ai_script_interval==3 && decoded.ai_script_near==35 &&
          decoded.scenery_script_interval==4 && decoded.scenery_script_near==80,
          "independent script cadence preferences round trip");
    const std::array<std::string_view,8> args{"--volume",".5","--no-traffic","--shadows",
        "--max-fps","100","--preset","City.oop"};
    auto o=Options::parse(args);
    check(!resolve_preferences(content,o) && o.volume==.5f && !o.cars && !o.walkers && !o.buses &&
          !o.trains && o.shadows && o.max_fps==100 && o.passenger_factor==115,"CLI precedence");
    fails([&]{Preferences::preset(content,"../settings.oop");},"escaped preset");
    fails([&]{profile.save(content,game/"bad.omsp");},"settings in installation");
    for(const char* text:{"volume nan","volume 0\nvolume 1","volume 0.3 tail","unknown 1","max-fps 4",
                          "ui-scale 49","ui-scale 151","mirror-size 257","mirror-interval 5","mirror-fps 501","mirror-range 49","mirror-range 1501",
                          "mipmaps 2","shadows 0.25","passenger-factor 501","particle-limit -1"}) {
        std::ofstream(saved)<<"OMSI_NATIVE_SETTINGS 1\n"<<text<<'\n';
        fails([&]{Preferences::read(saved);},text);
    }
    std::ofstream(saved)<<"another program's data";
    fails([&]{profile.save(content,saved);},"replacing unrelated settings");
    check(read_text(saved)=="another program's data","preserved unrelated data");
}

void weather_profiles() {
    const Workspace w;
    const auto game=w.root/"content";
    fs::create_directories(game/"Weather");
    fs::create_directories(game/"Texture");
    std::ofstream(game/"Texture/cloud.tga")<<"local texture";
    std::ofstream(game/"Weather/clouds.cfg")<<"\t[cloudtype]\nheader\ntexture\nscale\nsct\n"
        "[cloudtype]\nGrey bank\nCloud.tga\n2500\nsct\n[cloudtype]\nInvalid\n../other\n10\novc\n"
        "[cloudtype]\nBad size\nCloud.tga\n-1\nsct\n[cloudtype]\nDusk\nother.bmp\n1300\novc\n";
    const std::string name="Wärme.owt";
    std::ofstream(game/"Weather"/platform::path(name))<<"[precip]\n1\n125\n0\n-2\n0\n";
    Content c(game);
    {
        Options options;
        options.list_weather=true;
        std::ostringstream output;
        struct Restore {
            std::streambuf *original;
            ~Restore() { std::cout.rdbuf(original); }
        } restore{std::cout.rdbuf(output.rdbuf())};
        check(import_or_list(c,options) && output.str().contains(name+"\t"),
              "weather catalogue prints UTF-8 filenames");
    }
    auto types=cloud_types(c);
    check(types.size()==2 && cloud_type(types,"grey BANK")==&types[0] &&
          !types[0].texture.empty() && types[1].overcast && types[1].texture.empty(),"cloud catalogue");
    Atmosphere v;
    v.air.cloud_type="Grey bank";
    v.air.pressure=990;
    v.air.dewpoint=-8;
    v.air.visibility=50000;
    v.air.wetness=.5f;
    v.air.cloud_height=440;
    v.wind(5,90);
    check(close(v.speed(),5) && close(v.bearing(),90) && close(v.air.wind_x,-5) &&
          std::abs(v.air.wind_z)<.00001f,"east wind");
    v.rain=1;
    check(!v.snow() && close(v.visible_range(),100000.f/255),"rain visibility");
    v.temperature=-4;
    check(v.snow() && close(v.visible_range(),20000.f/255),"snow visibility");
    v.air.precipitation=1;
    v.air.snowy_road=true;
    check(!v.snow() && v.extended() && Atmosphere::decode(v.encode()).encode()==v.encode(),"atmosphere journal");
    auto target=w.root/"custom.owt";
    v.save(c,target);
    auto loaded=Atmosphere::user_file(target);
    check(loaded.air.pressure==990 && loaded.air.cloud_type=="Grey bank" && loaded.air.cloud_height==440 &&
          loaded.air.snowy_road && loaded.air.dewpoint==-8 && loaded.air.precipitation==1 &&
          close(loaded.air.wetness,.5f) && close(loaded.air.wind_x,-5),"weather export");
    v.save(c,target);
    fails([&]{v.save(c,game/"override.owt");},"preset in content");
    std::ofstream(target)<<"Existing unrelated text\n";
    fails([&]{v.save(c,target);},"overwrite unrelated preset");
    fails([&]{Atmosphere::decode(v.encode()+" trailing");},"weather trailing tokens");
    v.air.cloud_type="[snow]";
    fails([&]{v.encode();},"weather markup");
    v.air.cloud_type.clear();
    v.cloud=2;
    fails([&]{v.encode();},"invalid cloud scalar");
    v.cloud=0;
    v.air.wind_x=std::numeric_limits<float>::quiet_NaN();
    fails([&]{v.encode();},"invalid wind");
}

void filesystem() {
    const Workspace w;
    const auto game=w.root/"game";
    const auto sub=game/u8"ÄPFEL";
    const auto out=w.root/"output";
    fs::create_directories(sub);
    fs::create_directories(out);
    std::ofstream(sub/"LOAD.txt")<<"1";
    const bool case_sensitive = !fs::exists(sub/"load.TXT");
    if (case_sensitive) std::ofstream(sub/"load.TXT")<<"2";
    std::ofstream(sub/"depot.Hof")<<"depot";
    std::ofstream(out/"file.txt")<<"example";
    const bool escape_link = openbus::fixtures::symlink(out,game/"escape",true);
    const bool inside_link = openbus::fixtures::symlink(sub,out/"inside",true);
    fs::create_hard_link(sub/"LOAD.txt",out/"hard");
    const bool link = openbus::fixtures::symlink(out/"file.txt",out/"link");
    const bool broken = openbus::fixtures::symlink(out/"missing.txt",out/"broken");
    const Content content(game);
    check(content.require(u8"äpfel\\dePot.HOF")==sub/"depot.Hof","case folded path");
    check(content.require(u8"ÄPFEL/LOAD.txt")==sub/"LOAD.txt","exact case wins");
    if (case_sensitive) check(content.find(sub,"Load.Txt").empty(),"ambiguous spelling");
    else check(content.require(sub,"Load.Txt")==sub/"LOAD.txt","case insensitive filesystem");
    if (escape_link) {
        check(content.find("escape/file.txt").empty(),"directory symlink outside root");
        check(content.find("ESCAPE/FILE.TXT").empty(),"case-folded directory symlink outside root");
    }
    check(content.find("../output/file.txt").empty(),"outside root");
    check(content.find(out/"file.txt").empty(),"absolute outside root");
    std::ofstream(game/"missing.txt")<<"inside";
    check(content.find("../output/missing.txt").empty(),"nonexistent escaped path cannot resolve an inside alias");
#ifndef _WIN32
    std::ofstream(game/"stream:alias")<<"not an authorised content path";
    check(content.find("stream:alias").empty(),"colon rejected even if the file exists");
#endif
    check(content.find("C:\\test").empty(),"drive path");
    check(content.find(platform::path("ÄPFEL\0/LOAD.txt"sv)).empty(),"NUL in input");
    check(content.require(sub,u8"../ÄPFEL/LOAD.txt")==sub/"LOAD.txt","internal parent");
    verify_output(content,out/"fresh");
    verify_output(content,out/"file.txt");
    std::vector<fs::path> unsafe{sub/"new",out/"hard",out/"unknown/test",out,out/"../game/NEW"};
    if (inside_link) unsafe.push_back(out/"inside/new");
    if (link) unsafe.push_back(out/"link");
    if (broken) unsafe.push_back(out/"broken");
    for(auto file:unsafe) {
        fails([&]{verify_output(content,file);},file.string());
    }
}

void lighting() {
    auto e=render::Environment::outdoor(3600,0,0);
    check(e.night_factor(0,1)==1 && e.night_factor(1,1)==1,"continuous lighting");
    check(render::Environment::outdoor(43200,0,0).night_factor(0,0)==0,"sunlit street");
    unsigned lit=0;
    e.seconds=23*3600;
    for(unsigned i=0;i<1000;++i) if(e.in_use(2,i)) ++lit;
    check(lit>410 && lit<590,"independent home schedules");
    for(int mode:{2,3,4}) {
        e.seconds=3600;
        check(!e.in_use(mode,1),"closed at night");
        e.seconds=43200;
        check(e.in_use(mode,1),"open at noon");
        e.seconds=-3600;
        const bool open=e.in_use(mode,1);
        e.seconds=82800;
        check(e.in_use(mode,1)==open,"time wraps");
    }
    e.seconds=20*3600;
    check(e.in_use(2,1) && !e.in_use(3,1),"home and office");
    e.seconds=16.5f*3600;
    check(e.in_use(3,1) && !e.in_use(4,1),"office and school");
    e.seconds=43200;
    e.school_day=false;
    check(e.in_use(3,1) && !e.in_use(4,1),"school break");
    e.workday=false;
    check(!e.in_use(3,1) && e.in_use(2,1),"weekend and public holiday");
}

void mouse_driving() {
    input::MouseDrive drive;
    vehicle::State state;
    state.steer=.35f;
    state.throttle=.1f;
    state.brake=0;
    drive.enable(true);
    drive.point(0,0,1152,675);
    check(!drive.engaged() && drive.sample(0,.02f,{}).throttle==0,"mouse awaits explicit click");
    drive.engage(1152,0,1152,675,state);
    auto value=drive.sample(0,.02f,{});
    const float fraction=std::exp(-.6931f*20/980);
    check(close(value.steer,1-.65f*fraction) && close(value.throttle,1-.9f*fraction),"mouse engagement decay");
    for(int i=1;i<50;++i) value=drive.sample(0,.02f,{});
    check(value.steer==1 && value.throttle==1 && value.brake==0,"mouse direct after countdown");
    value=drive.sample(25,.02f,{0,.67f,0,1});
    check(close(value.steer,.4f) && value.throttle==0 && value.brake==.67f && value.clutch==1,
          "steering limit, emergency brake and clutch");
    drive.point(288,506.25f,1152,675);
    value=drive.sample(-15,.02f,{});
    check(value.steer==-.5f && value.brake==.5f && value.throttle==0,"mouse reverse direction");
    drive.point(-14,1856,1152,675);
    value=drive.sample(10,.02f,{});
    check(value.steer==-1 && value.brake==1 && value.throttle==0,"mouse edges");
    drive.point(576,337.5f,1152,675);
    drive.point(42,2,0,0);
    drive.point(std::numeric_limits<float>::infinity(),200,1152,675);
    value=drive.sample(10,.02f,{});
    check(value.steer==0 && value.brake==0 && value.throttle==0,"mouse neutral after invalid inputs");
    drive.suspend();
    check(drive.enabled() && !drive.engaged() && drive.sample(10,.02f,{.5f,0,0,0}).throttle==.5f,"mouse suspended");
    drive.enable(false);
    drive.engage(0,0,1152,675,state);
    check(!drive.engaged(),"disabled mouse stays off");
}

void test_image_list() {
    // A two-cell arrow in an original fixture. Each output must address the
    // top row of the bottom-up bitmap, ignoring the unused alpha byte.
    constexpr unsigned stride=52*4;
    std::string blob(82+stride*20,'\0');
    blob.replace(0,4,"IL\001\001");
    blob[4]=2;
    blob[10]=13;
    blob[12]=20;
    blob[28]='B';blob[29]='M';
    blob[38]=54;blob[42]=40;
    blob[46]=52;blob[50]=20;
    blob[54]=1;blob[56]=32;
    blob[82+stride*19+52+1]=27;
    blob[82+stride*19+52+2]=113;
    auto icon=MenuIcons::tile(blob,13,20,1);
    check(icon && icon->width==13 && icon->height==20 && icon->rgba.size()==13*20*4 &&
          icon->rgba[0]==113 && icon->rgba[1]==27 && !icon->rgba[2] && icon->rgba[3]==255,
          "image list BGR, orientation and tile");
    check(!MenuIcons::tile(blob,13,20,2) && !MenuIcons::tile(blob,68,68,0) &&
          !MenuIcons::tile(blob,13,20,-1),"image list bounds");
    for(auto size:{0u,8u,28u,45u,81u,82u,82+stride*20-1})
        check(!MenuIcons::tile(std::string_view(blob).substr(0,size),13,20,1),"truncated image list");
    for(int at:{0,10,12,28,38,42,46,50,54,56,58}) {
        auto bad=blob;
        bad[static_cast<std::size_t>(at)]=static_cast<char>(255);
        check(!MenuIcons::tile(bad,13,20,1),"invalid image list header");
    }
    std::string sheet=blob.substr(0,82);
    sheet.resize(82+4*272*68);
    sheet[10]=sheet[12]=sheet[50]=68;
    sheet[46]=16;sheet[47]=1;
    check(!MenuIcons::tile(sheet,68,68,0),"blank command cell");
    sheet[82]=92;
    const auto first_icon=MenuIcons::tile(sheet,68,68,0);
    check(first_icon && first_icon->rgba[3]==255 && first_icon->rgba[67*68*4+2]==92,
          "nonempty XRGB command icon");
    sheet[85]=static_cast<char>(192);
    const auto alpha_icon=MenuIcons::tile(sheet,68,68,0);
    check(alpha_icon && alpha_icon->rgba[3]==0 && alpha_icon->rgba[67*68*4+3]==192,
          "mixed alpha command icon");
    for(const auto& [w,h]:{std::pair{480,270},{1152,675},{3840,2160}}) {
        const IconLayout menu(w,h);
        for(int i=0;i<15;++i) {
            const auto x=menu.left(i),y=menu.top(i);
            check(menu.hit(x,y)==i && menu.hit(x+67*menu.scale,y+67*menu.scale)==i &&
                  menu.hit(x+68*menu.scale,y)==-1 && menu.hit(x,y+68*menu.scale)==-1,
                  "quick menu gaps");
        }
        check(!menu.arrow(menu.left(14),menu.top(14)) &&
              menu.arrow(menu.x+430*menu.scale,menu.y+240*menu.scale),"arrow isolated from commands");
    }
}

void test_daytime() {
    using namespace std::chrono;
    const auto leap=year{1992}/2/29;
    Daytime picker(leap,86399);
    picker.change(1);
    check(picker.time()==86399,"cap clock hours");
    picker.move(5);
    picker.change(1);
    check(picker.date()==year{1993}/2/28,"clamp leap day after year change");
    picker.digit(2);picker.digit(0);picker.digit(1);picker.digit(5);
    check(picker.date()==year{2015}/2/28,"four-digit year");
    picker.move(-1);
    picker.digit(1);picker.digit(9);
    check(picker.date()==year{2015}/1/28 && picker.enter()==Daytime::Result::Continue,
          "invalid numeric entry should not commit");
    picker.move(-4);
    picker.digit(0);picker.digit(5);
    check(picker.time()==21599 && picker.enter()==Daytime::Result::Apply,"input leading zero");
    constexpr std::array morning{8,7,6,5,4,4,4,5,6,7,8,8};
    constexpr std::array evening{16,17,18,19,19,20,20,19,18,17,16,15};
    for(std::size_t i=0;i<12;++i) {
        const auto month_no=static_cast<int>(i+1);
        check(Daytime::preset(month_no,0)==12 && Daytime::preset(month_no,2)==0 &&
              Daytime::preset(month_no,1)==evening[i] && Daytime::preset(month_no,3)==morning[i],
              "daytime preset");
    }
    for(auto [w,h]:{std::pair{480,270},{1152,675},{3840,2160}}) {
        Daytime edit(leap,20);
        const dialog::Layout layout(w,h,546,306);
        auto click=[&](float x,float y){return edit.click(layout.left(x),layout.top(y),w,h);};
        check(click(199,80)==Daytime::Result::Continue && edit.time()==17*3600,"dusk button");
        check(click(386,25)==Daytime::Result::Continue && edit.time()==17*3600+1,"seconds increment");
        check(click(282,80)==Daytime::Result::Continue && edit.time()==0,"night button");
        check(click(445,275)==Daytime::Result::Apply && click(340,275)==Daytime::Result::Cancel &&
              click(516,-16)==Daytime::Result::Cancel,"daytime apply and dismiss");
        render::Frame frame;
        frame.width=w;frame.height=h;
        edit.draw(frame);
        for(const auto& op:frame.ui.items) {
            check(op.x>=0 && op.x<static_cast<float>(w) && op.y>=0 && op.y<static_cast<float>(h),
                  "dialog visible");
        }
    }
}

void launcher_menu() {
    // Keep the batch launcher explicit about the menu and let the saved
    // preferences control presentation.
    std::ifstream launcher(fs::path(__FILE__).parent_path().parent_path().parent_path()/"build.bat");
    check(bool(launcher),"Windows build launcher is readable");
    bool opens_menu=false;
    for(std::string line;std::getline(launcher,line);) {
        const auto executable=line.find("omsi-native.exe\"");
        if(executable==std::string::npos) continue;
        std::istringstream flags(line.substr(executable+std::string_view("omsi-native.exe\"").size()));
        std::vector<std::string> storage;
        for(std::string arg;flags>>arg;) storage.push_back(std::move(arg));
        const std::vector<std::string_view> args(storage.begin(),storage.end());
        const auto launch=Options::parse(args);
        opens_menu=launch.menu && launch.start_screen && !launch.specified.contains("--vsync") &&
                   !launch.specified.contains("--no-vsync");
    }
    check(opens_menu,"Windows build launcher opens the main menu and respects saved VSync");
    const auto parse=[](std::initializer_list<std::string_view> args) {
        return Options::parse({args.begin(),args.size()});
    };
    auto enabled=parse({"--vsync"});
    auto disabled=parse({"--no-vsync"});
    auto benchmark=parse({"--vsync","--benchmark","5"});
    check(enabled.vsync && !disabled.vsync && !benchmark.vsync,"VSync switches and uncapped benchmark");
    // Serialize both states and preserve explicit CLI choices after loading.
    Workspace w;
    const auto profile=w.root/"vsync.omsp";
    std::ofstream(profile)<<Preferences::current(disabled).encode();
    const auto saved=Preferences::read(profile);
    auto interactive=parse({"--menu"});
    saved.apply(interactive);
    saved.apply(enabled);
    check(!interactive.vsync && enabled.vsync,"saved VSync restored and explicit enable honored");
    std::ofstream(profile)<<Preferences::current(enabled).encode();
    const auto defaults=Preferences::read(profile);
    defaults.apply(disabled);
    defaults.apply(benchmark);
    check(!disabled.vsync && !benchmark.vsync,"explicit disable and benchmark override saved VSync");
}

void parsing() {
    lighting();
    mouse_driving();
    launcher_menu();
    auto parse=[](std::initializer_list<std::string_view> args) {
        return Options::parse({args.begin(),args.size()});
    };
    check(parse({"--mouse-drive"}).mouse_drive,"mouse command option");
    const auto route_check=parse({"--route-audit","route.json"});
    check(route_check.headless && route_check.autodrive && !route_check.verify_trip && !route_check.collisions &&
          !parse({"--drive","bend.drive","--route-audit","route.json"}).autodrive &&
          parse({"--sheet","wheels"}).sheet==Sheet::Wheels,"route audit defaults");
    fails([&]{parse({"--route-audit","report.csv"});},"audit extension");
    fails([&]{parse({"--tyre-response","101"});},"tyre response range");
    fails([&]{parse({"--suspension-response","-1"});},"suspension response range");
    fails([&]{parse({"--passenger-balance","101"});},"passenger balance range");
    fails([&]{parse({"--route-audit","report.json","--benchmark","12"});},"audited benchmark");
    const auto initial_capture=parse({"--capture","first.png","--capture-initial"});
    check(initial_capture.capture_initial && initial_capture.frames==1,"single initial capture");
    fails([&]{parse({"--capture-initial"});},"initial render needs a capture");
    fails([&]{parse({"--capture-initial","--capture","a.png","--frames","2"});},"initial capture is one frame");
    const auto sequence=parse({"--hidden","--render-every-frame","--frames","12","--capture","warm.png"});
    check(sequence.render_every_frame && sequence.frames==12 && !sequence.frame_chart &&
          !parse({"--hidden","--frames","12"}).render_every_frame,"optional hidden rendering history");
    fails([&]{parse({"--render-every-frame"});},"replay needs a hidden window");
    fails([&]{parse({"--hidden","--render-every-frame","--headless"});},"replay needs a renderer");
    fails([&]{parse({"--hidden","--render-every-frame","--benchmark","10"});},"separate timing and capture runs");
    for(auto option:{"--headless","--autodrive","--demo"})
        fails([&]{parse({"--mouse-drive",option});},"mouse mode needs a manual desktop");
    fails([&]{parse({"--mouse-drive","--camera","free"});},"mouse view conflict");
    check(parse({"--sheet","actions"}).sheet==Sheet::Actions &&
          parse({"--sheet","labels"}).sheet==Sheet::Labels,"command sheets");
    const auto settings=parse({"--date","1992-02-29","--time","5:01:09","--cloud","0.32",
        "--temperature","-30","--season","spring","--range","1200","--size","1600x960",
        "--no-traffic","--walkers","6","--seed","4294967295","--camera","passenger",
        "--trip","3","--match-trip","--frames","600","--verify-trip"});
    check(parse({"--buses","0","--trains","16"}).trains==16 && parse({"--buses","0"}).trains==4,
          "rail scheduling can run separately from buses");
    check(parse({"--player-script-interval","2"}).player_script_hz==25 &&
          parse({"--player-script-hz","50"}).player_script_hz==50 &&
          Options{}.player_script_hz==60,"player script cadence and legacy alias");
    check(Options{}.ai_script_interval==5 && Options{}.scenery_script_interval==5 &&
          Options{}.ai_script_near==0 && Options{}.scenery_script_near==0,
          "other sound scripts default to 10 Hz at every distance");
    fails([&]{parse({"--player-script-hz","55"});},"unsupported player script rate");
    fails([&]{parse({"--player-script-interval","3"});},"player script cadence bound");
    fails([&]{parse({"--ai-script-interval","0"});},"vehicle sound script cadence bound");
    fails([&]{parse({"--scenery-script-near","361"});},"scenery script distance bound");
    fails([&]{parse({"--trains","17"});},"train traffic upper bound");
    check(settings.headless && settings.autodrive && settings.verify_trip,"trip verification");
    check(settings.frames==600 && settings.explicit_frames,"explicit tick count");
    check(settings.width==1600 && settings.height==960 && settings.view==View::Passenger,"presentation");
    check(settings.walkers==6 && !settings.cars && !settings.buses && !settings.trains && settings.seed==UINT32_MAX,"override order");
    check(date_string(settings.date)=="1992-02-29" && settings.time==18069,"clock parsing");
    check(settings.explicit_time && settings.explicit_trip && settings.match_trip,"explicit selection");
    check(settings.season=="spring" && close(settings.temperature,-30) && close(settings.cloud,.32f),"climate");
    check(clock_string(-1)=="23:59:59" && clock_string(86401)=="00:00:01","time wrap");
    auto timed=parse({"--benchmark","2","--warmup","3","--benchmark-step","0","--headless",
                      "--benchmark-csv","test.csv","--benchmark-report","run.svg"});
    check(timed.benchmark.samples==2 && timed.frames==5 && timed.benchmark.steps==0 &&
          timed.benchmark.csv=="test.csv" && timed.needs_scene(),"benchmark flags");
    const auto unicode_benchmark=parse({"--game-dir","Äpfel","--benchmark","1",
                                        "--benchmark-csv","Äpfel.csv","--benchmark-report","Äpfel.svg"});
    check(unicode_benchmark.root==fs::path(u8"Äpfel") &&
          unicode_benchmark.benchmark.csv==fs::path(u8"Äpfel.csv") &&
          unicode_benchmark.benchmark.report==fs::path(u8"Äpfel.svg"),"UTF-8 benchmark paths");
    const auto unicode_capture=parse({"--capture","Äpfel.png","--scene-report","Äpfel.json"});
    check(unicode_capture.capture==fs::path(u8"Äpfel.png") &&
          unicode_capture.scene_report==fs::path(u8"Äpfel.json"),"UTF-8 capture paths");
    check(parse({"--situation","Äpfel.osn"}).situation==fs::path(u8"Äpfel.osn"),
          "UTF-8 saved situation path");
    check(parse({"--benchmark","1"}).driving_aids &&
          !parse({"--no-driving-aids"}).driving_aids && parse({"--hud-editor"}).hud_editor &&
          parse({"--benchmark","1","--driving-aids"}).driving_aids,
          "explicit navigation workload for fixed samples");
    const auto kowloon=parse({"--benchmark-kowloon"});
    check(kowloon.benchmark.sweep_seconds==600 && kowloon.autodrive &&
          !kowloon.vsync && kowloon.max_fps==0 &&
          kowloon.map=="HK West Kowloon" && kowloon.bus=="Vehicles/Dennis_Eniro500/ATE_MKI_voith.bus" &&
          kowloon.hof=="Vehicles/Dennis_Enviro500MMC/HK West Kowloon.hof" &&
          kowloon.livery=="Replay" && kowloon.schedule=="8A.ttl" &&
          kowloon.selection.tour==1 && kowloon.selection.trip==14 && kowloon.spawn==6 &&
          kowloon.time==13*3600+20*60 && kowloon.cars==100 && kowloon.walkers==100 &&
          kowloon.buses==50 && kowloon.passenger_factor==20 && kowloon.view==View::Cab && kowloon.range==500 &&
          kowloon.traffic_interval==1 && kowloon.mirror_interval==2 && kowloon.mirror_fps==60 && kowloon.stagger_mirrors,
          "Kowloon benchmark scenario defaults");
    check(parse({"--benchmark-kowloon","--benchmark-sweep","5"}).benchmark.sweep_seconds==5,
          "short sweep smoke test");
    check(parse({"--benchmark-kowloon","--range","800"}).range==800,
          "Kowloon benchmark range override");
    const auto driving=parse({"--benchmark-sweep","5","--autodrive","--max-fps","240"});
    check(!driving.vsync && driving.max_fps==0,"visible benchmarks are uncapped");
    check(!parse({"--benchmark","1"}).vsync && parse({}).vsync,
          "fixed benchmarks disable vsync; normal drives retain it");
    fails([&]{parse({"--benchmark-kowloon","--headless"});},"sweep must be visible");
    fails([&]{parse({"--benchmark-kowloon","--benchmark","1"});},"conflicting benchmarks");
    fails([&]{parse({"--benchmark-sweep","5"});},"sweep requires automatic driving");
    fails([&]{parse({"--benchmark","0"});},"no samples");
    fails([&]{parse({"--benchmark","1","--frames","10"});},"two frame counts");
    fails([&]{parse({"--benchmark","1","--verify-trip"});},"two stop conditions");
    fails([&]{parse({"--benchmark","1","--capture","one.png"});},"include readback");
    fails([&]{parse({"--benchmark","1","--benchmark-report","one.html"});},"report extension");
    fails([&]{parse({"--benchmark","1","--benchmark-step","101"});},"step size");
    check(parse({"--benchmark","10","--benchmark-hz","144"}).benchmark.display_hz==144,
          "interpolated display benchmark");
    fails([&]{parse({"--benchmark-hz","120"});},"rate without benchmark");
    fails([&]{parse({"--benchmark","1","--benchmark-hz","0"});},"zero display rate");
    fails([&]{parse({"--benchmark","1","--benchmark-hz","60","--benchmark-step","1"});},
          "ambiguous benchmark rate");
    fails([&]{parse({"--warmup","1"});},"no benchmark");
    check(parse({"--headless"}).frames==600 && parse({"--hidden"}).frames==1,"frame defaults");
    for(auto key:{"--date","--game-dir","--no-such-option","--schedule","--capture"})
        fails([&]{parse({key});},key);
    for(auto date:{"1991-02-29","0000-01-01","1992-5-2","1991-10-32","2000-00-22","1992.01.01"})
        fails([&]{parse({"--date",date});},date);
    for(auto time:{"24:00","12:60","12:10:60","24",":01","1:"})
        fails([&]{parse({"--time",time});},time);
    fails([&]{parse({"--weather","in.owt","--user-weather","alt.owt"});},"competing presets");
    fails([&]{parse({"--wind-speed","81"});},"wind bound");
    check(parse({"--sheet","settings"}).sheet==Sheet::Settings,"preferences panel");
    check(parse({"--sheet","settings-network"}).settings_tab==SettingsTab::Network &&
          !parse({"--no-remote-buses"}).remote_buses &&
          !parse({"--offline"}).share_drive() && parse({"--online"}).share_drive() &&
          !parse({"--headless"}).share_drive() && !parse({"--frames","10"}).share_drive(),
          "network settings and interactive-only sharing");
    fails([&]{parse({"--player-name","   "});},"blank display name");
    fails([&]{parse({"--player-name","bad\tname"});},"invalid name separator");
    fails([&]{parse({"--multiplayer","ws://localhost:8080"});},"websocket driver URL");
    check(parse({"--sheet","settings-traffic"}).settings_tab==SettingsTab::Traffic &&
          parse({"--sheet","settings-mirrors"}).settings_tab==SettingsTab::Mirrors &&
          parse({"--sheet","settings-sound"}).settings_tab==SettingsTab::Sound &&
          parse({"--sheet","settings-general"}).settings_tab==SettingsTab::General &&
          parse({"--sheet","settings-effects"}).settings_tab==SettingsTab::Effects,
          "direct preferences tabs");
    const auto culling=parse({"--min-object-size","0.013","--min-mirror-object-size","0.046","--mirror-min-pixels","3","--max-complexity","2"});
    check(close(culling.min_object_size,.013f) && close(culling.min_mirror_object_size,.046f) && culling.mirror_min_pixels==3 && culling.max_complexity==2,"independent graphics culling options");
    fails([&]{parse({"--min-object-size","0.3"});},"invalid object-size threshold");
    check(parse({"--traffic-interval","2","--buses","100"}).traffic_interval==2,
          "half-rate traffic option");
    fails([&]{parse({"--traffic-interval","0"});},"invalid traffic interval");
    check(parse({}).cars==100 && parse({}).buses==20 && parse({}).seamless_traffic &&
          parse({}).adaptive_traffic && !parse({"--traffic-model","vanilla"}).adaptive_traffic &&
          parse({"--traffic-model","adaptive"}).adaptive_traffic,
          "car following is opt-in and independent of the traffic interval");
    fails([&]{parse({"--traffic-model","bad"});},"invalid car following model");
    check(parse({"--sheet","pause"}).sheet==Sheet::Pause,"pause capture");
    check(parse({"--menu"}).start_screen && parse({"--menu-page","start"}).start_screen &&
          !parse({"--menu-page","service"}).start_screen,"start screen selection");
    const auto rear=parse({"--look-at","bus","0","1.25","-10","0","1","-5","22"});
    check(rear.view==View::Free && rear.reference_view && rear.reference_view->space==ReferenceView::Space::Bus &&
          close(rear.reference_view->eye,{0,1.25f,-10}) && close(rear.reference_view->target,{0,1,-5}) &&
          close(rear.reference_view->fov,22),"rear view");
    auto road=parse({"--look-at","tile","0","-1","248.3","2.4","97.2","249.59","0.1","91.8","34"}).reference_view;
    check(road && road->space==ReferenceView::Space::Tile && road->tile_x==0 && road->tile_z==-1 &&
          close(road->eye,{248.3f,2.4f,97.2f}) && close(road->target,{249.59f,.1f,91.8f}),"tile view");
    fails([&]{parse({"--look-at","world","1","2","3","1","2","3","45"});},"null view direction");
    fails([&]{parse({"--look-at","world","1","2","3","1","2","4","131"});},"lens bound");
    fails([&]{parse({"--look-at","tile","1","2","3","1","2","4","30"});},"missing arguments");
    fails([&]{parse({"--camera","cab","--look-at","bus","1","2","3","1","2","4","45"});},"competing cameras");
    for(auto [width,height]:{std::pair{480,270},{420,496},{1152,675},{1152,676},{3840,2160}}) {
        PauseForm form(width,height);
        render::Frame pause;
        pause.width=width; pause.height=height;
        form.draw(pause,-1,-1);
        const auto& out=pause.ui;
        check(out.items.size()==4+2*PauseForm::rows.size() && out.items[0].w<=static_cast<float>(width) &&
              out.items[0].h<=static_cast<float>(height),"pause fits window");
        for(int i=0;i<int(PauseForm::rows.size());++i) {
            const auto& rect=out.items.at(4+2*static_cast<std::size_t>(i));
            check(form.hit(rect.x,rect.y)==i && form.hit(rect.x+rect.w-1,rect.y+rect.h-1)==i &&
                  form.hit(rect.x+rect.w,rect.y)==-1 && form.hit(rect.x,rect.y+rect.h)==-1 &&
                  form.hit(rect.x-1,rect.y)==-1,"pause half-open buttons");
        }
    }
    fails([&]{parse({"--preset","current","--settings","one.omsp"});},"competing settings");
    fails([&]{parse({"--mirror-size","191"});},"mirror resolution");
    const auto mirrors=parse({"--mirror-size","512","--mirror-interval","4","--mirror-fps","35",
                              "--stagger-mirrors","--no-dynamic-mirrors","--no-mipmaps"});
    check(mirrors.mirror_size==512 && mirrors.mirror_interval==4 && mirrors.mirror_fps==35 &&
          mirrors.stagger_mirrors && !mirrors.dynamic_mirrors && !mirrors.mipmaps,"mirror rendering options");
    fails([&]{parse({"--mirror-interval","0"});},"zero mirror interval");
    fails([&]{parse({"--mirror-interval","5"});},"mirror interval limit");
    fails([&]{parse({"--mirror-fps","501"});},"mirror FPS limit");
    fails([&]{parse({"--mirror-range","49"});},"short mirror range");
    fails([&]{parse({"--mirror-range","1501"});},"excessive mirror range");
    auto range=parse({"--resume","saved.omjourney","--mirror-range","65","--static-occlusion"});
    check(range.mirror_range==65 && range.static_occlusion,"resumed drive keeps presentation controls");
    check(!parse({"--static-occlusion","--no-static-occlusion"}).static_occlusion,
          "explicitly disable static occlusion");
    const auto distance=std::ranges::find(preferences(),"mirror-range"sv,&Preference::name);
    check(distance!=preferences().end() && distance->page==Page::Display &&
          distance->display(range)=="65 m","mirror range control");
    distance->change(range,-1);
    check(!range.mirror_range && distance->display(range)=="Full distance","restore full mirror range");
    distance->change(range,1);
    check(range.mirror_range==50,"minimum mirror range step");
    fails([&]{parse({"--max-fps","2"});},"very low FPS");
    fails([&]{parse({"--ticket-mode","3"});},"ticket mode");
    fails([&]{parse({"--passenger-factor","501"});},"passenger demand");
    check(parse({"--sheet","weather"}).sheet==Sheet::Weather,"weather controls");
    auto lesson=parse({"--tutorial","2","--lesson","1110","--language","hun"});
    check(lesson.tutorial==2 && lesson.lesson==1110 && lesson.language=="HUN" && lesson.reading_lesson &&
          lesson.situation=="Tutorials/FAST.osn" && lesson.situation_vehicle==0,"tutorial allocation");
    check(!parse({"--tutorial","1","--no-ui"}).reading_lesson,"read with HUD off");
    check(parse({"--tutorial","3","--situation-vehicle","1"}).situation_vehicle==1,"tutorial bus override");
    check(parse({"--menu-page","tutorials"}).setup_page==SetupPage::Tutorials,"tutorials tab");
    fails([&]{parse({"--tutorial","0"});},"tutorial zero");
    fails([&]{parse({"--tutorial","5"});},"tutorial five");
    fails([&]{parse({"--language","../"});},"language path");
    fails([&]{parse({"--lesson","1234"});},"orphan lesson");
    fails([&]{parse({"--situation-vehicle","0"});},"orphan vehicle");
    fails([&]{parse({"--tutorial","1","--situation","a.osn"});},"tutorial opening");
    auto imported=parse({"--situation","a.osn","--date","1991-09-29","--destination","0","--line","13N"});
    check(imported.selection.service_date==imported.date && imported.sign.code==0 && imported.sign.line=="13N",
          "situation date and sign");
    check(!parse({"--situation","a.osn","--base-timetable"}).selection.service_date,"base timetable");
    check(parse({"--list-inputs","--controls","none"}).list_inputs,"input device inventory");
    check(parse({"--input-setup","--hidden"}).input_setup,"input capture");
    fails([&]{parse({"--input-setup","--headless"});},"input setup needs desktop");
    fails([&]{parse({"--input-setup","--terminal"});},"input and terminal overlap");
    check(parse({"--terminal","--inspect-frame"}).terminal,"live terminal");
    check(parse({"--list-routes"}).list_routes,"HOF route table");
    fails([&]{parse({"--terminal","--menu"});},"terminal + menu");
    fails([&]{parse({"--terminal","--sheet","destination"});},"terminal + sign");
    fails([&]{parse({"--terminal","--headless"});},"terminal needs scene");
    check(parse({"--sheet","timetable"}).sheet==Sheet::Timetable,"timetable sheet");
    check(parse({"--sheet","maintenance","--workshop","0","--fuel","0","--wear","0"}).fuel==0.f,"empty tank");
    fails([&]{parse({"--workshop","1","--spawn","0"});},"duplicate placement");
    fails([&]{parse({"--workshop","12","--match-trip"});},"conflicting workshop and trip");
    fails([&]{parse({"--workshop","12","--list-workshops"});},"conflicting workshop modes");
    check(parse({"--resume","save","--timetable-project","extra.omt"}).timetable_project=="extra.omt",
          "matching timetable project allowed on restore");
    fails([&]{parse({"--timetable-project","file.ttl"});},"requires a manifest");
    auto custom=parse({"--place","-24","1","0","17.25","-90"});
    check(custom.pose && custom.pose->tile_x==-24 && custom.pose->tile_z==1 &&
          custom.pose->position.z==17.25f && std::abs(custom.pose->rotation[1]+.70710678f)<.00001f &&
          custom.schedule=="none","manual starting point");
    fails([&]{parse({"--place","1","1","0","0","0","--workshop","1"});},"conflicting starts");
    fails([&]{parse({"--place","1","1","-12","10","20"});},"negative local coordinate");
    fails([&]{parse({"--place","1","1","12","10","nan"});},"heading");
    fails([&]{parse({"--wear","5"});},"wear limit");
    fails([&]{parse({"--fuel","1.2"});},"excess fuel");
    fails([&]{parse({"--fuel","-.01"});},"negative fuel");
    fails([&]{parse({"--chrono","--base-timetable"});},"conflicting chronology");
    fails([&]{parse({"--situation","one","--map","two"});},"conflicting opening map");
    fails([&]{parse({"--destination","-1"});},"negative sign code");
    fails([&]{parse({"--line",""});},"empty sign");
    fails([&]{parse({"--resume","x","--no-standins"});},"geometry policy in replay");
    fails([&]{parse({"--headless","--sheet","destination"});},"headless sheet");
    fails([&]{parse({"--menu","--sheet","destination"});},"competing menus");
    fails([&]{parse({"--headless","--menu"});},"headless menu");
    fails([&]{parse({"--headless","--capture","image.png"});},"headless readback");
    fails([&]{parse({"--verify-trip","--demo"});},"driver conflict");
    fails([&]{parse({"--demo","--drive","example"});},"drive conflict");
    fails([&]{parse({"--rain","nan"});},"NaN rain");
    fails([&]{parse({"--frames","1e3"});},"invalid frames");
    fails([&]{parse({"--cars","-1"});},"negative traffic");
    fails([&]{parse({"--range","1200.5"});},"range limit");
    fails([&]{parse({"--size","1024x0"});},"height limit");
    fails([&]{parse({"--season","unknown"});},"season");
    check(parse({"--trip-count","3"}).trip_count==3,"number of trips");
    fails([&]{parse({"--trip-count","0"});},"empty tour");
    fails([&]{parse({"--trip-count","257"});},"long tour");
    auto audit=parse({"--inspect-frame","--manual"});
    check(audit.manual && audit.inspect_frame && audit.headless && audit.needs_scene() && audit.frames==1,"inspect scene");
    fails([&]{parse({"--inspect-frame","--capture","x.png"});},"inspect and capture");
    const Workspace w;
    const auto path=w.root/"a.drive";
    std::ofstream(path)<<"# demo\n\n0 drive\n0 parking \r\n1 steer -0.25 # left\n2 trigger test\n";
    auto commands=read_commands(path);
    check(commands.size()==4 && commands[1].name=="parking" && commands[2].parameter=="-0.25" &&
          commands[3].name=="trigger" && commands[3].frame==2,"ordered drive commands");
    std::ofstream(path)<<"0 clutch 1\n15 shift 1\n60 shift 0\n95 shift -1\n";
    check(read_commands(path).back().parameter=="-1","reverse manual selector");
    for(auto line:{"0 shift 7","1 shift -2","4 shift","9 shift 0.5","1 drive\n0 neutral","2 headlights 3","0 brake nan","-1 horn","3 steer 1.1",
                   "0 throttle -0.1","1 unknown","4 trigger","0 clutch","xy"}) {
        std::ofstream(path)<<line;
        fails([&]{read_commands(path);},line);
    }
}

Mesh triangle() {
    Mesh m;
    m.vertices={{{-1,-1,0},{0,0,-1}},{{0,1,0},{0,0,-1}},{{1,-1,0},{0,0,-1}}};
    m.indices={0,1,2};
    m.materials.emplace_back();
    m.parts={{0,3,0}};
    return m;
}

void frame_math() {
    {
        using namespace std::chrono_literals;
        const auto start=InteriorCameraTransition::Clock::time_point{};
        vehicle::Camera from, target;
        from.position={1,2,3}; from.yaw=3.f; from.fov=50;
        target.position={3,4,5}; target.yaw=-3.f; target.fov=70;
        InteriorCameraTransition transition{from,start,400ms};
        const auto first=transition.sample(target,start);
        const auto middle=transition.sample(target,start+200ms);
        const auto end=transition.sample(target,start+400ms);
        check(first.position==from.position && end.position==target.position && end.yaw==target.yaw,
              "camera transition preserves exact endpoints");
        check(middle.position==Point3{2,3,4} && std::abs(middle.yaw-std::numbers::pi_v<float>)<.001f && middle.fov==60,
              "camera transition interpolates position, shortest heading and field of view");
        InteriorCameraTransition interrupted{middle,start+200ms,400ms};
        check(interrupted.sample(from,start+200ms).position==middle.position,
              "interrupted viewpoint transition starts at current pose");
    }
    for(float aspect:{16.f/9,21.f/9,32.f/9}) {
        render::Camera camera;
        camera.aspect=aspect;
        for(float strength:{0.f,.5f,1.f}) {
            for(float squeeze:{0.f,.5f,1.f}) {
                const render::PaniniProjection projection(camera,strength,squeeze);
                for(float x:{-1.f,-.75f,-.25f,0.f,.25f,.75f,1.f}) {
                    const auto source=projection.inverse(x,.8f);
                    const auto output=projection.project(source[0],source[1]);
                    check(close(output[0],x) && close(output[1],.8f) &&
                          std::abs(source[0])<=1.0001f && std::abs(source[1])<=.8001f,
                          "Panini inverse matches projection and fills viewport");
                }
                check(close(projection.project(1,0)[0],1) &&
                      (strength==0 || projection.project(.5f,0)[0]>.5f),
                      "Panini retains horizontal FOV and compresses edge stretching");
                if(squeeze==1)
                    check(close(projection.project(.5f,.8f)[1],.8f),
                          "full Panini squeeze preserves vertical framing");
            }
        }
    }
    const auto right=Mat4::rotation({0,1,0},std::numbers::pi_v<float>/2);
    const auto pose=Mat4::translation({3,4,5})*right;
    check(close(pose.vector({0,0,1}),{1,0,0}),"right turn");
    check(close(pose.point({0,0,1}),{4,4,5}),"rotation before translation");
    check(close(local_listener(pose,pose.point({1,2,3})),{1,2,3}),"listener");
    const auto linear=Mat4::scale({3,1,1})*Mat4::rotation({0,1,0},.78539816f);
    auto sphere=render::transform({{0,0,0},1},linear);
    check(sphere.radius>=2.9999f && sphere.radius<3.001f,"rotated nonuniform bounds");
    render::Camera camera;
    camera.position={1,0,0};
    camera.aspect=1;
    camera.near_plane=.25f;
    camera.far_plane=250;
    camera.vertical_fov=90;
    check(close(camera.view().point(camera.position),{}),"view origin");
    check(close(camera.ray(0,0),{0,0,1}) && close(camera.ray(1,1),normalized({1,1,1})),"rays");
    for(auto zero:{false,true}) {
        const auto m=camera.projection(zero);
        auto depth=[&](float z){return m.point({0,0,z}).z/(z*m.m[11]+m.m[15]);};
        check(close(depth(camera.near_plane),zero?0.f:-1.f),"near depth");
        check(close(depth(camera.far_plane),1),"far depth");
        check(depth(1)>depth(.8f),"depth ordering");
    }
    check(!camera.visible({1,0,-1},.1f) && !camera.visible({1,0,251},.9f),"depth culling");
    check(camera.visible({11.2f,0,10},1.f) && !camera.visible({13,0,10},1.f),"frustum edge");
    vehicle::Camera glass;
    glass.position={0,2,4};
    glass.yaw=std::numbers::pi_v<float>;
    glass.distance=.42f;
    glass.fov=52;
    const auto reflected=mirror_camera(glass,pose,pose.point({-1,3,2}));
    check(close(reflected.forward,pose.vector(normalized({1,-1,-2}))) &&
          close(reflected.position,pose.point(glass.position)),"mirror eye ray reflected about authored normal");
    check(close(reflected.aspect,1.6f) && close(reflected.near_plane,.1f) &&
          close(reflected.far_plane,100000.f) && close(reflected.vertical_fov,52.f),
          "mirror projection independent of the visibility radius");
    check(close(mirror_camera(glass,pose,pose.point({1,3,2})).forward,pose.vector(normalized({-1,-1,-2}))),
          "mirror parallax with eye movement");
    vehicle::Camera seat;
    seat.position={0,2,2};
    glass.position={-1.35f,2,4};
    glass.yaw=2.53f;
    const auto corrected=fit_side_mirror(glass,seat,.46f);
    const auto neutral=mirror_camera(corrected,{},seat.position);
    check(neutral.forward.x<-.12f && neutral.forward.x>-.28f && neutral.forward.z<-.96f &&
          close(neutral.forward.y,0),"fitted glass keeps rearward lane in the crop");
    check(close(fit_side_mirror(corrected,seat,.46f).yaw,corrected.yaw) &&
          !close(mirror_camera(corrected,{},{-.4f,2,2}).forward,neutral.forward),
          "fitted side mirror preserves plausible calibration and parallax");
    render::Frame frame;
    frame.width=800; frame.height=600; frame.camera.aspect=4.f/3;
    frame.camera.vertical_fov=90;
    render::Draw panel;
    Material mirror_material;
    mirror_material.name="Reflexion2.bmp";
    check(mirror_index(mirror_material)==2,"mirror material fallback");
    mirror_material.texture="cab/REFLEXION5.BMP";
    check(mirror_index(mirror_material)==5,"case insensitive mirror texture");
    for(auto file:{"cab/myreflexion5.bmp","reflexion6.bmp","reflexion01.bmp","body.bmp",":mirror/0"}) {
        mirror_material.texture=file;
        check(!mirror_index(mirror_material),"only exact mirror filenames redirect");
    }
    auto mirror_mesh=std::make_shared<Mesh>(triangle());
    for(auto& v:mirror_mesh->vertices) {
        v.position*=.5f;
        v.u=v.position.x+.5f;
        v.v=v.position.y+.5f;
    }
    panel.mesh=mirror_mesh;
    panel.world=Mat4::translation({0,0,10});
    check(mirror_resolution(frame,panel,panel.mesh->parts[0],1024)==64,"small projected mirror target");
    panel.world=Mat4::translation({0,0,2});
    MirrorPanel area;
    check(mirror_resolution(frame,panel,panel.mesh->parts[0],1024,&area)==256 &&
          close(area.left,.40625f) && close(area.right,.59375f) &&
          close(area.top,.375f) && close(area.bottom,.625f),"near mirror projects to the HUD");
    check(mirror_resolution(frame,panel,panel.mesh->parts[0],128)==128,"mirror resolution respects user maximum");
    auto cropped_mesh=std::make_shared<Mesh>(*panel.mesh);
    for(auto& v:cropped_mesh->vertices) {v.u*=.25f; v.v*=.25f;}
    panel.mesh=cropped_mesh;
    check(mirror_resolution(frame,panel,panel.mesh->parts[0],1024,&area)==1024 &&
          close(area.left,.40625f) && close(area.top,.375f),
          "cropped mirror UVs preserve texel density without moving the visible panel");
    auto clipped=std::make_shared<Mesh>(*panel.mesh);
    clipped->vertices[2].position.z=-2.5f;
    panel.mesh=clipped;
    check(mirror_resolution(frame,panel,panel.mesh->parts[0],1024,&area)==1024 &&
          area.left>=0 && area.right==1 && area.bottom==1 && area.top<area.bottom,
          "clip mirror triangles at the near plane before fitting driving aids");
    panel.mesh=cropped_mesh;
    panel.world=Mat4::translation({100,0,2});
    check(mirror_resolution(frame,panel,panel.mesh->parts[0],1024,&area)==0 &&
          area.left==area.right && area.top==area.bottom,"offscreen mirror releases HUD space");
    for(auto [width,height]:{std::pair{480,270},std::pair{800,600},std::pair{1366,768},
                             std::pair{2560,1080},std::pair{600,900}}) {
        const auto scale=Canvas::factor(width,height);
        const float w=float(width)/scale,h=float(height)/scale;
        std::array<MirrorPanel,3> glass_panels{{
            {.09f,.01f,.18f,.5f},{.86f,0,.99f,.5f},{0,.01f,.11f,.7f}}};
        auto layout=DrivingHeader::fit(w,h,128,100,glass_panels);
        check(layout.scale==1 && layout.route_x>w*.18f &&
              layout.status_x+DrivingHeader::status_width<w*.86f &&
              layout.route_x+DrivingHeader::route_width<layout.status_x,
              "route, clock and auto status clear both upper mirrors");
        for(auto& p:glass_panels) p.top=.4f;
        layout=DrivingHeader::fit(w,h,128,100,glass_panels);
        check(layout.route_x==22 && layout.status_x==w-22-DrivingHeader::status_width,
              "low glass leaves the top corners available");
    }
    const std::array narrow{MirrorPanel{0,0,.28f,.5f},MirrorPanel{.72f,0,1,.5f}};
    const auto compact=DrivingHeader::fit(1200,675,128,100,narrow);
    check(compact.scale<1 && compact.route_x>336 &&
          compact.route_x+DrivingHeader::route_width*compact.scale<compact.status_x &&
          compact.status_x+DrivingHeader::status_width*compact.scale<864,
          "narrow opening scales both driving panels together");
    const auto practice=DrivingHeader::fit(1200,675,128,100,narrow,true);
    check(practice.y>91 && practice.route_x>336 &&
          practice.status_x+DrivingHeader::status_width*practice.scale<864,
          "move below a centered practice badge when narrow mirrors prevent a single row");
    const std::array corner{MirrorPanel{0,0,.1f,.7f}};
    const auto following=DrivingHeader::fit(1200,675,128,100,corner,true);
    check(following.y==DrivingHeader::top && following.route_x>120 &&
          following.route_x+DrivingHeader::route_width*following.scale<434 &&
          following.status_x>766,"keep both panels beside the follow badge where possible");
    const std::array zoomed{MirrorPanel{0,0,1,1}};
    const auto fallback=DrivingHeader::fit(1152,675,128,100,zoomed,true);
    check(fallback.route_x>=0 && fallback.route_x+DrivingHeader::route_width*fallback.scale<410 &&
          fallback.status_x>742 && fallback.status_x+DrivingHeader::status_width*fallback.scale<=1152,
          "full-screen glass preserves readable separate instruments");
    MirrorScale scale;
    check(scale.update(512,1024)==512 && scale.update(1024,1024)==1024,"mirror resolution grows immediately");
    for(int i=0;i<7;++i)
        check(scale.update(256,1024)==1024,"avoid repeated mirror downscale allocation");
    check(scale.update(256,1024)==256,"stable dynamic downscale");
    check(scale.update(1024,512)==512 && scale.update(256,128)==128,"maximum change takes effect immediately");
    auto surface=triangle();
    surface.vertices[0].u=.72f;
    surface.vertices[1].u=.5f;
    surface.vertices[2].u=.28f;
    surface.vertices[1].v=-1;
    const auto to_right=pose.vector({1,0,0});
    check(mirror_reversed(surface,surface.parts.front(),pose,to_right),"reversed authored mirror crop");
    std::swap(surface.vertices.front().u,surface.vertices.back().u);
    check(!mirror_reversed(surface,surface.parts.front(),pose,to_right),"ordinary mirror mapping");
    surface.vertices[1].v=0;
    check(!mirror_reversed(surface,surface.parts.front(),pose,to_right),"degenerate UV fallback");
    auto invalid=camera;
    invalid.aspect=std::numeric_limits<float>::infinity();
    fails([&]{invalid.projection();},"infinite aspect");
    auto m=std::make_shared<Mesh>(triangle());
    render::validate(*m);
    std::vector<Clickable> items;
    for(auto z:{4.f,2.f,-1.f,.05f,5.1f}) items.push_back({m,Mat4::translation({1,0,z}),std::to_string(z)});
    check(intersect(camera,items,0,0)==std::to_string(2.f),"nearest dashboard control");
    check(intersect(camera,items,.99f,.99f).empty(),"outside dashboard");
    m->parts[0].first_index=UINT32_MAX;
    fails([&]{render::validate(*m);},"primitive extent overflow");
    *m=triangle();m->parts[0].index_count=2;
    fails([&]{render::validate(*m);},"incomplete triangle");
    *m=triangle();m->indices[1]=3;
    fails([&]{render::validate(*m);},"invalid vertex");
    *m=triangle();m->vertices[2].u=NAN;
    fails([&]{render::validate(*m);},"NaN UV");
    auto noon=render::Environment::outdoor(43200,.1f,0);
    auto midnight=render::Environment::outdoor(0,0,1.25f);
    check(noon.shadows && noon.sun.y>0 && noon.light.y>.5f,"sun up");
    check(!midnight.shadows && midnight.light.x==0 && midnight.rain==1.f &&
          midnight.cloud>=.94f && midnight.fog_density>noon.fog_density,"night storm");
}

void landscape_geometry() {
    TerrainGrid grid;
    for(int z=0;z<grid.stride;++z) for(int x=0;x<grid.stride;++x)
        grid.elevations[std::size_t(z*grid.stride+x)]=float(x*2+z);
    auto ground=terrain(grid,{{"a","b","",4,8},{"c","","m",2,1},{"ignored","","",2,1}},{1,2,3},300);
    auto& mesh=*ground.mesh;
    render::validate(mesh);
    check(mesh.vertices.size()==3721 && mesh.indices.size()==21600,"terrain dimensions");
    check(mesh.parts.size()==2 && mesh.materials[1].blend && ground.bindings.size()==2 &&
          ground.bindings[1].coverage_mask=="m","layer selection");
    check(close(mesh.vertices.front().normal,normalized({-.4f,1,-.2f})),"edge normal");
    check(close(mesh.vertices.back().position,{300,179.977f,300}),"tile extent");
    check(close(ground.world.point({}),{1,2,3}),"tile origin");
    check(mesh.vertices.front().v==1 && mesh.vertices.back().v==0,"terrain UV direction");
    check(!ground.casts_shadow,"terrain bias");
    Workspace cache;
    const auto folder=cache.root/"terrain";
    const auto compare_cache=[&] {
        const auto cached=terrain(grid,{}, {},300,folder);
        check(mesh.indices==cached.mesh->indices && mesh.vertices.size()==cached.mesh->vertices.size(),
              "terrain cache topology");
        for(std::size_t i=0;i<mesh.vertices.size();++i) {
            const auto& a=mesh.vertices[i];
            const auto& b=cached.mesh->vertices[i];
            check(a.position==b.position && a.normal==b.normal && a.u==b.u && a.v==b.v,
                  "terrain cache preserves exact vertices");
        }
    };
    compare_cache();
    compare_cache();
    const auto entry=fs::directory_iterator(folder)->path();
    fs::resize_file(entry,12);
    compare_cache();
    check(fs::file_size(entry)>12,"truncated terrain cache is replaced");
    auto altered=grid;
    altered.elevations.front()+=1;
    check(terrain(altered,{}, {},300,folder).mesh->vertices.front().position!=mesh.vertices.front().position &&
          terrain(grid,{}, {},200,folder).mesh->vertices.back().position.x==200,
          "terrain cache includes elevation and width");
    fails([&]{terrain(grid,{}, {},0);},"tile width");
    TerrainMap map;
    map.tiles={{-3,4,"",{},300},{0,6,"",{},300},{-4,2,"",{},300}};
    map.set_grid(0,TerrainGrid{});
    world::Tile land;
    land.index=0;
    land.water_mesh.vertices.resize(4);
    for(auto& v:land.water_mesh.vertices) v.position.y=-1;
    check(map_patches(land,map,{}).empty(),"buried water does not flood the map");
    for(auto& v:land.water_mesh.vertices) v.position.y=1;
    auto water=map_patches(land,map,{10,0,12});
    check(water.size()==30 && water.front().water && close(water.front().lo.x,10) &&
          close(water.back().hi.z,312),"exposed water strips respect tile origin");
    land.water_mesh={};
    for(int i=0;i<6;++i) {
        auto& tree=land.objects.emplace_back();
        tree.tree=true;
        tree.transform=Mat4::translation({float(i%3)*6+1,0,float(i/3)*11+1});
    }
    const auto park=map_patches(land,map,{});
    check(!park.empty() && !park.front().water,"dense vegetation adds green space");
    land.objects.resize(1);
    check(map_patches(land,map,{}).empty(),"single tree is not a park");
    auto locations=tile_origins(map,0);
    check(close(locations[0],{}) && close(locations[1],{900,0,600}) && close(locations[2],{-300,0,-600}),"signed tile offsets");
}

void fleet_rosters() {
    Workspace w;
    fs::create_directories(w.root/"Vehicles");
    std::ofstream(w.root/"Vehicles/City.bus");
    std::ofstream(w.root/"Vehicles/Older.bus");
    const auto list=w.root/"ailists.cfg";
    std::ofstream(list) << "[ailist]\n0\n-1\n1\nVehicles\\Older.bus\n"
                           "[aigroup_depot]\nLegacy\nTown\n[aigroup_depot_typgroup]\n0\n"
                           "101\nPlate101\n[end]\n"
                           "[aigroup_depot]\nModern\nCity.hof\n[aigroup_depot_typgroup_2]\n"
                           "Vehicles\\City.bus\n202\tPlate202\tBlue\n[end]\n";
    const auto fleet=read_fleet(Content(w.root),list);
    check(fleet.size()==2 && fleet[0].bus.filename()=="Older.bus" &&
          fleet[0].hof=="Town" && fleet[0].number=="101", "legacy indexed depot roster and HOF");
    check(fleet[1].bus.filename()=="City.bus" && fleet[1].hof=="City.hof" &&
          fleet[1].paint=="Blue", "modern depot roster and HOF");
}

void scenery_frusta() {
    Placement object;
    object.transform = Mat4::translation({100, 0, 110});
    object.bounds = render::Bounds{{0, 0, 110}, 2};
    render::Camera camera;
    camera.forward = {0, 0, 1};
    camera.aspect = 1;
    const std::array views{render::Frustum(camera)};
    check(!views.front().visible(object.transform.point({}), 20) &&
          object.visible(camera.position, false, views, 500),
          "offset scenery survives origin outside the frustum");
    camera.forward = {0, 0, -1};
    const std::array behind{render::Frustum(camera)};
    check(!object.visible(camera.position, false, behind, 500) &&
          object.visible(camera.position, true, behind, 500),
          "offscreen scenery preserves nearby shadow casters");
    const std::array mirrors{behind.front(), views.front()};
    check(object.visible(camera.position, false, mirrors, 500),
          "secondary frustum retains reflected scenery");
    check(object.visible(camera.position, false, views, 109) &&
          !object.visible(camera.position, false, views, 100),
          "scenery range uses nearest bound edge");
    object.bounds.reset();
    check(object.visible(camera.position, false, behind, 500),
          "unbounded animations reach renderer");
}

void remote_bus_models(Session& sim, const fs::path& map, const fs::path& vehicles) {
    check(sim.options.buses==0,"remote models independent of scheduled traffic");
    Fleet empty(sim);
    check(!empty.remote_model("peer"),"no AI buses leaves marker only");
    fs::create_directories(vehicles/"model");
    std::ofstream(vehicles/"model/body.x") << R"(xof 0302txt 0032
        Mesh body {3;0;0;0;,1;0;0;,0;1;0;;1;3;0,1,2;;}
    )";
    std::ofstream(vehicles/"remote.cfg") << "[mesh]\nmodel/body.x\n";
    auto spec=read_text(vehicles/"test.bus");
    spec.resize(spec.find("[model]"));
    for(const auto name:{"Metro.bus","Town.bus","Express.bus","Expired.bus"})
        std::ofstream(vehicles/name,std::ios::binary) << spec
            << "\n[boundingbox]\n2.5\n12\n3\n0\n0\n1.5\n[model]\nremote.cfg\n";
    std::ofstream(map/"ailists.cfg")
        << "[ailist]\n0\n-1\n1\nVehicles\\Town.bus\n"
           "[aigroup_depot]\nOld\nTown\n[aigroup_depot_typgroup]\n0\n17\nPlate\n[end]\n"
           "[aigroup_depot]\nNew\nMetro\n"
           "[aigroup_depot_typgroup_2]\nVehicles\\Metro.bus\n1\n2\n[end]\n"
           "[aigroup_depot_typgroup_2]\nVehicles\\test.bus\n3\n[end]\n"
           "[aigroup_depot_typgroup_2]\nVehicles\\Expired.bus\n4\t\t\t\t19000101\n[end]\n"
           "[aigroup_2]\nExtra\n\nVehicles\\Express.bus\t2\nVehicles\\Missing.bus\t1\n[end]\n";
    Fleet fleet(sim);
    bool town=false,metro=false,express=false;
    for(int i=0;i<32;++i) {
        const auto id="peer-"+std::to_string(i);
        const auto model=fleet.remote_model(id);
        check(model && fleet.remote_model(id)==model,"stable random AI bus for remote player");
        const auto file=model->info().source.filename();
        check(file=="Town.bus" || file=="Metro.bus" || file=="Express.bus","only usable current AI buses");
        town |= file=="Town.bus";
        metro |= file=="Metro.bus";
        express |= file=="Express.bus";
    }
    check(town && metro && express,"remote players use both depot formats and weighted AI groups");
    const auto match=fleet.remote_model("known");
    check(fleet.remote_model("peer-1",match)==match,"installed model takes priority");
    sim.options.standins=false;
    check(!fleet.remote_model("missing") && fleet.remote_model("known",match)==match,
          "disabled substitutions preserve exact models only");
    sim.options.standins=true;
}

void remote_bus_frame(Session& sim, Presentation& scene) {
    const auto camera=scene.build_reused(800,600).camera;
    auto& peer=sim.peers.at(0);
    peer.position=camera.position+camera.forward*30.f;
    const auto visible=[&] {
        const auto& frame=scene.build_reused(800,600);
        return std::ranges::any_of(frame.draws,[](const auto& draw) {
            return draw.mesh && draw.source.layer==render::Layer::Services &&
                   draw.source.id==0x70000000u;
        });
    };
    check(visible(),"nearby online bus has 3D geometry with scheduled traffic disabled");
    sim.options.remote_buses=false;
    check(!visible() && sim.peers.size()==1,"marker-only mode keeps peer");
    sim.options.remote_buses=true;
    check(visible(),"restoring 3D shows the same player");
    sim.peers.clear();
    check(!visible(),"disconnected peer leaves reused frames");
}

void installed_remote_bus(const fs::path& root) {
    Options options;
    options.root=root;
    options.headless=options.inspect_frame=true;
    options.schedule="none";
    options.range=150;
    options.cars=options.walkers=options.trains=options.buses=0;
    options.standins=false;
    Session sim(options);
    Presentation scene(sim);
    auto& peer=sim.peers.emplace_back();
    peer.id="0123456789abcdef01234567";
    peer.model=model_id(sim.selection.vehicle.bus,sim.content);
    remote_bus_frame(sim,scene);
}

void multiplayer_motion() {
    auto peers=parse_peers(
        "0123456789abcdef01234567\tMaya\tCitybus\t8P\tPier\t0\t0\t0\t359\t10\t34\t2\t6\ttrue\tmodel\t1000000\n"
        "0123456789abcdef01234568\tBob\tCitybus\t8P\tPier\t0\t0\t0\t90\t9\t34\t2\t6\ttrue\tmodel\tbad\n",{});
    check(peers.size()==1 && peers.front().timestamp==1,"relay sample timestamp");
    RemoteMotion motion;
    auto bus=peers.front();
    motion.push(bus,10);
    bus.timestamp=1.1;
    bus.position.z=1;
    bus.heading=1;
    motion.push(bus,10.1);
    motion.push(bus,10.18);
    check(motion.sample(bus,10.2) && std::abs(bus.position.z-.5f)<.001f &&
          std::abs(std::remainder(bus.heading,360.f))<.001f,"midpoint and wrapped heading");
    check(motion.sample(bus,10.205) && bus.position.z>.54f,"sub-tick presentation");
    check(motion.sample(bus,10.3) && bus.position.z>1.49f,"brief extrapolation");
    check(motion.sample(bus,11) && bus.position.z<2.21f,"bounded extrapolation");
    check(!motion.sample(bus,13.11),"duplicate snapshots cannot refresh stale poses");
    bus.position.z=100;
    bus.timestamp=1.2;
    motion.push(bus,10.25);
    check(motion.sample(bus,10.26) && bus.position.z==100,"teleport resets playback");
    bus.position.z=99;
    bus.timestamp=1.3;
    bus.speed=0;
    motion.push(bus,10.4);
    check(motion.sample(bus,10.46) && bus.position.z<99.5f && bus.position.z>99,
          "reverse braking with jitter");
    check(motion.sample(bus,10.6) && bus.position.z==99,"stopped bus stays still");
}

void automatic_contacts() {
    Workspace w;
    const auto map=w.root/"Maps/Test";
    const auto vehicles=w.root/"Vehicles";
    fs::create_directories(map);
    fs::create_directories(vehicles);
    const auto vehicle_fixture=fs::path(__FILE__).parent_path().parent_path()/"vehicle";
    for(const auto name : {"test.bus","test.osc"})
        fs::copy_file(vehicle_fixture/name,vehicles/name);
    std::ofstream(vehicles/"test.osc",std::ios::app)
        <<"\n{trigger:blinker_left_set} 1 (S.L.lights_sw_blinker) {end}\n"
          "{trigger:cp_fahrerfenster_opn_drag} (L.S.mouse_x) -500 / (S.L.window) {end}\n"
          "{trigger:kw_scheinwerfer_toggle} (L.L.lights_abbl) ! (S.L.lights_abbl) {end}\n"
          "{trigger:kw_fernlicht_toggle} (L.L.lights_sw_fern) ! (S.L.lights_sw_fern) {end}\n"
          "{trigger:blinker_right_set} 2 (S.L.lights_sw_blinker) {end}\n"
          "{trigger:blinker_off} 0 (S.L.lights_sw_blinker) {end}\n"
          "{trigger:blinker_warn_toggle} (L.L.lights_sw_warnblinker) ! (S.L.lights_sw_warnblinker) {end}\n"
          "{trigger:cp_licht_unterdeck_toggle} (L.L.cp_licht_unterdeck_sw) ! (S.L.cp_licht_unterdeck_sw) {end}\n"
          "{trigger:cp_klappfenster_UR1} (L.L.cp_klappfenster_UR1) ! (S.L.cp_klappfenster_UR1) {end}\n"
          "{trigger:cp_heizluefter_toggle} (L.L.cp_heizluefter_sw) ! (S.L.cp_heizluefter_sw) {end}\n"
          "{trigger:bus_doorfront0} (L.L.brake) 0.5 > {if} (L.L.door_0) ! (S.L.door_0) {endif} {end}\n";
    std::ofstream(vehicles/"test.bus",std::ios::app) << "\n[model]\nmodel.cfg\n"
        "[add_camera_driver]\n0.6\n3.8\n1.8\n0\n70\n-90\n0\n"
        "[add_camera_pax]\n0.4\n-1.5\n2.1\n0\n55\n0\n0\n";
    std::ofstream(vehicles/"model.cfg") << "Headless collision fixture\n";
    std::ofstream(map/"global.cfg") << "[map]\n0\n0\ntile.map\n"
        "[entrypoints]\n1\n-1\n0\n0\n100\n1\n100\n0\n0\n0\n1\n0\nStart\n";
    std::ofstream(map/"tile.map") << "[version]\n14\n[terrain]\n";
    {
        std::ofstream grid(map/"tile.map.terrain",std::ios::binary);
        const auto word=[&](std::uint32_t value) {
            for(int bit=0;bit<32;bit+=8)
                grid.put(static_cast<char>((value>>bit)&255));
        };
        word(60);
        for(int n=0;n<3721;++n) word(std::bit_cast<std::uint32_t>(1.f));
    }
    Options options;
    options.root=w.root;
    options.map="Test";
    options.bus="test.bus";
    options.schedule=options.hof=options.tickets="none";
    options.headless=options.collisions=true;
    options.cars=options.walkers=options.buses=options.trains=0;
    options.range=80;
    {
        const auto scenery=w.root/"Scenery/Guidance";
        fs::create_directories(scenery/"model");
        std::ofstream(scenery/"arrow.sco")
            <<"[onlyeditor]\n[helparrow]\n[nocollision]\n"
              "[texttexture]\n0\ntest\n32\n32\n0\n255\n255\n255\n"
              "[mesh]\narrow.x\n[matl]\nlabel.bmp\n0\n[useTextTexture]\n0\n[matl_alpha]\n1\n";
        std::ofstream(scenery/"editor.sco")
            <<"[onlyeditor]\n[mesh]\narrow.x\n";
        std::ofstream(scenery/"model/arrow.x")<<R"(xof 0302txt 0032
            Mesh arrow {
                3;0;0;0;,1;0;0;,0;1;0;;1;3;0,1,2;;
                MeshTextureCoords {3;0;0;,1;0;,0;1;;}
                MeshMaterialList {1;1;0;;
                    Material {1;1;1;1;;8;0;0;0;;0;0;0;;TextureFilename {"label.bmp";}}
                }
            }
        )";
        std::ofstream objects(map/"tile.map",std::ios::app);
        objects<<"[object]\n0\nScenery/Guidance/arrow.sco\n501\n100\n110\n2\n90\n0\n0\n1\n8A\n"
               <<"[object]\n0\nScenery/Guidance/editor.sco\n502\n100\n112\n2\n0\n0\n0\n0\n";
    }
    {
        auto visual=options;
        visual.inspect_frame=true;
        Session guidance(visual);
        remote_bus_models(guidance,map,vehicles);
        Presentation presentation(guidance);
        {
            const auto pose=presence_pose(guidance,"town","Town",{},true);
            check(std::ranges::count(pose,'\t')==15,"presence upload fields");
            auto saved_route=std::move(guidance.route);
            guidance.route=openbus::app::Route{};
            auto& trip=guidance.route;
            trip.stands.resize(6);
            trip.services.resize(2);
            trip.services[0].last=2;
            trip.services[1].first=2;
            trip.services[1].last=5;
            trip.service=1;
            trip.index=3;
            trip.served=true;
            trip.onboard=14;
            trip.stands[4].stop.name="Pier";
            check(presence_pose(guidance,"town","Town",{},true).contains("\tPier\t") &&
                  presence_pose(guidance,"town","Town",{},true).contains("\t14\t2\t4\t1\t"),
                  "progress and next stop use the active trip");
            guidance.route=std::move(saved_route);
            guidance.peers=parse_peers(
                "0123456789abcdef01234567\tMaya\tCitybus\t8P\tPier\t100\t1\t130\t90\t9\t34\t2\t6\ttrue\tmodel\n"
                "0123456789abcdef01234568\tBob\tCitybus\t8P\tPier\tnan\t1\t130\t90\t9\t34\t2\t6\ttrue\tmodel\n",
                {100,0,100});
            check(guidance.peers.size()==1 && guidance.peers.front().position.z==30 &&
                  guidance.peers.front().details()=="Maya | Citybus | 32 km/h | 34 pax | 8P 2/6 Pier | Horn",
                  "remote coordinates and route details");
            guidance.peers.front().position=guidance.state().transform().point({0,0,70});
            Minimap minimap;
            render::Frame frame;
            frame.width=1280; frame.height=720;
            minimap.draw(frame,guidance,presentation);
            check(minimap.hits.size()==1 &&
                  minimap.pick(minimap.hits.front().x,minimap.hits.front().y)==guidance.peers.front().id,
                  "online minimap selection");
            remote_bus_frame(guidance,presentation);
            minimap.draw(frame,guidance,presentation);
            check(minimap.hits.empty(),"online minimap disconnect");
        }
        for(const auto& widget:hud_templates()) {
            const auto text=hud_text(widget.pattern,&guidance);
            check(!text.contains('{'),"all overlay templates resolve");
        }
        const auto saved_layout=guidance.options.hud;
        guidance.options.hud={{"brake",0},{"throttle",1},{"clutch",2},{"rpm",3}};
        render::Frame bars;
        bars.width=1920; bars.height=1080;
        draw_labels(bars,guidance,guidance.options,{});
        check(std::ranges::count_if(bars.ui.items,[](const auto& i){
            return i.kind==render::Overlay::Kind::Box && close(i.h,9.6f);
        })>=4,"pedal and RPM tracks");
        guidance.options.hud={{"brake",0}};
        guidance.options.hud.front().width=280;
        guidance.options.hud.front().height=60;
        bars.ui={};
        bars.width=1152; bars.height=675;
        draw_labels(bars,guidance,guidance.options,{});
        check(std::ranges::any_of(bars.ui.items,[](const auto& i){
            return i.kind==render::Overlay::Kind::Box && close(i.w,260) && close(i.h,20);
        }),"bar dimensions change both the length and thickness of the track");
        guidance.options.hud=saved_layout;
        const auto marker=[](const render::Frame& frame) {
            return std::ranges::find_if(frame.draws,[](const auto& draw) {
                return draw.source.layer==render::Layer::Scenery && draw.source.id==501;
            });
        };
        const auto& region=guidance.landscape.loaded.at(0);
        check(region.route_markers.size()==1 && region.route_markers.front().model->instances().empty(),
              "only help arrows are retained outside ordinary scenery");
        check(region.route_markers.front().labels==std::vector<std::string>{"8A"},"route marker retains authored label");
        guidance.options.route_markers=false;
        const auto hidden=presentation.build(800,600);
        check(marker(hidden)==hidden.draws.end(),"disabled route markers hidden");
        guidance.options.driving_aids=true;
        const auto hud_only=presentation.build(800,600);
        check(marker(hud_only)==hud_only.draws.end(),"F8 display does not enable route markers");
        guidance.options.driving_aids=guidance.options.ui=false;
        guidance.options.route_markers=true;
        const auto shown=presentation.build(800,600);
        const auto found=marker(shown);
        check(found!=shown.draws.end() && !found->casts_shadow &&
              found->world.m==region.route_markers.front().transform.m &&
              shown.images.contains(":text/route-marker0/501/0") &&
              std::ranges::none_of(shown.draws,[](const auto& draw) {return draw.source.id==502;}),
              "authored arrow pose is visible without other editor helpers or shadows");
        const auto& borrowed=presentation.build_reused(800,600);
        check(marker(borrowed)!=borrowed.draws.end(),"borrowed frame shows route marker");
        guidance.options.route_markers=false;
        const auto& removed=presentation.build_reused(800,600);
        check(marker(removed)==removed.draws.end(),"disabling route markers removes retained route marker");
        guidance.options.route_markers=true;
        const auto& restored=presentation.build_reused(800,600);
        check(marker(restored)!=restored.draws.end(),"route marker restored without tile reload");
    }
    float previous_progress=0;
    std::vector<std::string> phases;
    Session sim(options,[&](std::string_view label,float fraction){
        check(fraction>=previous_progress && fraction<=1.f,
              "map loading progress stays within bounds and never regresses");
        previous_progress=fraction;
        phases.emplace_back(label);
    });
    {
        using namespace std::chrono_literals;
        const auto start=InteriorCameraTransition::Clock::time_point{};
        Cameras cameras(sim);
        {
            PhotoMode mode;
            const auto prior=cameras.camera(sim,1);
            mode.open(sim,cameras);
            render::Frame f;
            f.camera=cameras.camera(sim,1);
            mode.apply(f);
            check(mode.output_height()==0,"camera uses the window size by default");
            mode.row=8;
            for(int height : {1080,1440,2160,0}) {
                mode.adjust(sim,1);
                check(mode.output_height()==height,"camera output preset");
            }
            mode.resolution=1;
            for (float aspect : {1.f,2.4f}) {
                render::Frame preview,shot;
                preview.camera.aspect=aspect;
                shot.camera.aspect=16.f/9;
                mode.apply(preview);
                mode.apply(shot);
                const float ratio=aspect/shot.camera.aspect;
                check(length(preview.camera.ray(std::min(1.f,1/ratio),std::min(1.f,ratio))-
                             shot.camera.ray(1,1))<.0001f,"capture corner matches camera guides");
            }
            mode.resolution=0;
            mode.row=0;
            const float fill=f.camera.vertical_fov;
            check(mode.sensor==6 && std::abs(f.effects.photo.gain-1)<.0001f,"neutral ALEXA camera");
            mode.gate=3;
            mode.iso*=2;
            mode.shift_x=100;
            mode.roll=30;
            mode.apply(f);
            check(f.camera.vertical_fov>fill && std::abs(f.effects.photo.gain-2)<.0001f,
                  "overscan covers full sensor and ISO doubles light");
            check(f.camera.visible(f.camera.position+f.camera.ray(0,0)*20,.1f) &&
                  length(f.camera.ray(f.camera.shift_x,0)-f.camera.forward)<.001f,
                  "shifted lens rays agree with visibility");
            mode.page=1;
            mode.entry="0";
            mode.commit(sim);
            mode.apply(f);
            check(mode.focal==.112f && f.camera.vertical_fov<179,"extreme wide focal length remains projectable");
            mode.page=3;
            mode.row=2;
            mode.entry="100";
            mode.commit(sim);
            check(mode.filter.near_end>mode.filter.near_start,"ordered blur bounds");
            mode.focus_bus(sim,cameras);
            check(mode.filter.focus==1 && mode.filter.distance>0,"focus on player bus");
            check(!sim.landscape.loaded.empty(),"loaded camera collision fixture");
            auto& buildings=sim.landscape.loaded.begin()->second.buildings;
            cameras.free_position={0,100,0};
            cameras.yaw=cameras.pitch=0;
            buildings.push_back({Mat4::translation({0,100,1}),{-1,-1,-.1f},{1,1,.1f}});
            mode.fly(cameras,sim,{0,0,1},2,false);
            check(cameras.free_position.z>=0 && cameras.free_position.z<1,"camera cannot cross building");
            mode.collision=0;
            mode.fly(cameras,sim,{0,0,1},2,false);
            check(cameras.free_position.z>1,"camera collision toggle");
            buildings.pop_back();
            mode.close(cameras);
            check(cameras.camera(sim,1)==prior,"photo mode restores prior view");
        }
        sim.options.camera_transition_ms=0;
        cameras.select(View::Cab,sim);
        const auto first=cameras.camera(sim,1,1,start);
        cameras.cycle(1,sim,start);
        const auto second=cameras.camera(sim,1,1,start);
        check(length(first.position-second.position)>.1f,"Vanilla camera switches instantly");
        cameras.cycle(-1,sim,start);
        sim.options.camera_transition_ms=400;
        cameras.cycle(1,sim,start);
        const auto initial=cameras.camera(sim,1,1,start);
        const auto midway=cameras.camera(sim,1,1,start+200ms);
        check(length(initial.position-first.position)<.0001f &&
              length(midway.position-first.position)>.01f && length(midway.position-second.position)>.01f,
              "camera starts at previous pose and progresses smoothly");
        check(length(cameras.camera(sim,1,1,start+400ms).position-second.position)<.0001f,
              "camera reaches exact authored endpoint");
        cameras.cycle(1,sim,start+200ms);
        const auto interrupted=cameras.camera(sim,1,1,start+200ms);
        check(length(interrupted.position-midway.position)<.0001f &&
              length(interrupted.forward-midway.forward)<.0001f,"interrupted transition starts from current pose");
        cameras.select(View::Passenger,sim,start+200ms);
        check(length(cameras.camera(sim,1,1,start+200ms).position-interrupted.position)<.0001f,
              "switching to passenger view starts from current interior position");
        check(length(cameras.camera(sim,1,1,start+600ms).position-interrupted.position)>.1f,
              "passenger switch reaches its own authored pose");
        cameras.select(View::Exterior,sim);
        cameras.select(View::Cab,sim);
        sim.options.camera_transition_ms=0;
        cameras.rotate(.3f,.1f);
        cameras.zoom(2);
        const auto cab=cameras.camera(sim,1);
        cameras.toggle_free(sim);
        const auto origin=cameras.free_position;
        cameras.fly({1,1,1},.5f,16,false);
        check(close(length(cameras.free_position-origin),8.f),"diagonal flight respects speed");
        const auto moved=cameras.free_position;
        cameras.fly({0,1,0},.25f,9,true);
        check(close(cameras.free_position-moved,{0,10,0}),"boosted vertical flight");
        cameras.toggle_free(sim);
        const auto back=cameras.camera(sim,1);
        check(cameras.view==View::Cab && close(cab.position,back.position) &&
              close(cab.forward,back.forward) && close(cab.vertical_fov,back.vertical_fov),
              "free flight restores the selected cab orientation and zoom");
    }
    check(previous_progress>.9f &&
          std::ranges::any_of(phases,[](const auto& phase){return phase.starts_with("Loading tile 1 of ");}) &&
          std::ranges::find(phases,"Preparing player vehicle"sv)!=phases.end() &&
          std::ranges::find(phases,"Preparing road traffic and scheduled services"sv)!=phases.end(),
          "map loading reports tile, vehicle and traffic preparation");
    {
        auto assisted=options;
        assisted.tyre_response=assisted.suspension_response=assisted.passenger_balance=0;
        assisted.junction_grades=false;
        assisted.auto_indicators=assisted.auto_heating=assisted.auto_interior_lights=true;
        Session driver(assisted);
        auto &locals=driver.bus->machine().locals;
        driver.time(0);
        driver.weather(0,0,5);
        locals["cabinair_temp"]=15;
        check(driver.action(vehicle::Action::IndicatorLeft),"left indicator available");
        driver.step();
        check(driver.bus->indicator_direction()==-1 && driver.bus->climate().heater_on &&
              locals.at("cp_licht_unterdeck_sw")==1,"cold dark cabin enables heat and lights without cancelling early");
        for(int i=0;i<60;++i) driver.step({.steer=-.7f});
        check(driver.bus->indicator_direction()==-1,"indicator stays on through turn");
        for(int i=0;i<60;++i) driver.step({.steer=.2f});
        check(driver.bus->indicator_direction()==0,"indicator cancels on crossing centre");
        check(driver.action(vehicle::Action::IndicatorRight) && driver.action(vehicle::Action::ToggleHazards),"hazards available");
        for(int i=0;i<60;++i) driver.step({.steer=.7f});
        for(int i=0;i<60;++i) driver.step();
        check(locals.at("lights_sw_blinker")==2 && locals.at("lights_sw_warnblinker")==1,"hazards survive steering return");
        driver.time(43200);
        locals["cabinair_temp"]=25;
        for(int i=0;i<51;++i) driver.step();
        check(!driver.bus->climate().heater_on && locals.at("cp_klappfenster_ur1")==1 &&
              locals.at("cp_licht_unterdeck_sw")==0,"warm daylight opens windows and disables heating and passenger lights");
        locals["cabinair_temp"]=17;
        for(int i=0;i<51;++i) driver.step();
        check(locals.at("cp_klappfenster_ur1")==0,"windows close after cooling");
        Workspace saved;
        check(driver.drag("cp_fahrerfenster_opn",-250,10) && locals.at("window")==.5f,"window drag trigger");
        check(!driver.drag("missing",1,1),"unsupported drag");
        vehicle::State beam;
        check(Session::in_beam(beam,{25,0,100}) && Session::in_beam(beam,{0,0,230}) &&
              !Session::in_beam(beam,{0,0,-10}) &&
              !Session::in_beam(beam,{35,0,100}) && !Session::in_beam(beam,{0,0,250}),"beam cone");
        WeatherPanel panel;
        panel.show(driver);
        panel.action(driver,WeatherPanel::Key::Previous);
        for (char letter:std::string("EGLL")) check(panel.search(letter),"station search");
        render::Frame preview;
        preview.width=1280; preview.height=720;
        panel.draw(preview,driver);
        check(std::ranges::any_of(preview.ui.items,[](const auto &i){return i.text.starts_with("EGLL");}),"METAR dropdown");
        assisted.auto_doors=true;
        assisted.auto_lights=true;
        {
            Session test(assisted);
            test.time(0);
            test.bus->machine().locals["lights_sw_fern"]=0;
            for(int i=0;i<115;++i) test.step({.steer=-.65f},true);
            check(test.state().headlights && test.bus->machine().locals.at("lights_sw_fern")==1,"full beams clear night");
            check(test.bus->indicator_direction()==-1,"AUTO signals left");
            auto &parked=test.landscape.loaded.begin()->second.parked_bodies;
            parked.push_back({123,test.state().transform(),{2,2,5},{0,0,20}});
            for(int i=0;i<6;++i) test.step({},true);
            check(test.state().headlights && test.bus->machine().locals.at("lights_sw_fern")==0,"vehicle ahead dips beams");
            parked.pop_back();
            for(int i=0;i<80;++i) test.step({},true);
            check(test.bus->machine().locals.at("lights_sw_fern")==0,"dip persists through short gap");
            parked.push_back({124,test.state().transform(),{2,2,5},{24,0,100}});
            for(int i=0;i<9;++i) test.step({},true);
            parked.pop_back();
            for(int i=0;i<100;++i) test.step({},true);
            check(test.bus->machine().locals.at("lights_sw_fern")==0,"traffic restarts the full two seconds");
            test.step({},true);
            check(test.bus->machine().locals.at("lights_sw_fern")==1,"full beams resume after clear interval");

            float twilight=0;
            while(twilight<43200 && test.sky.altitude(test.state().date,twilight)<-3.f) twilight+=60;
            test.time(twilight);
            for(int i=0;i<120;++i) test.step({},true);
            check(test.state().headlights && test.bus->machine().locals.at("lights_sw_fern")==0,
                  "twilight uses dipped headlights only");

            test.time(43200);
            for(int i=0;i<50;++i) test.step({},true);
            check(!test.state().headlights && test.bus->machine().locals.at("lights_sw_fern")==0 &&
                  test.bus->indicator_direction()==0,"daylight and straight road");
            test.options.logbook=saved.root/"empty.logbook";
            test.report.commit(test);
            check(!fs::exists(test.options.logbook),"skip empty duty");
        }
        assisted.save=saved.root/"assisted.omsi";
        Journey recorded(assisted);
        recorded.sim.drag("cp_fahrerfenster_opn",-125,0);
        recorded.sim.action(vehicle::Action::IndicatorRight);
        for(int i=0;i<60;++i) recorded.step(false,{.steer=.7f});
        for(int i=0;i<60;++i) recorded.step(false);
        recorded.save(assisted.save);
        check(preview_journey(assisted.save).version==15,"assist save version");
        Options restored;
        restored.root=w.root;
        restored.resume=assisted.save;
        restored.headless=true;
        restored.tyre_response=restored.suspension_response=restored.passenger_balance=100;
        restored.junction_grades=true;
        prepare_resume(restored);
        check(!restored.tyre_response && !restored.suspension_response && !restored.passenger_balance &&
              !restored.junction_grades,
              "legacy journey restores Vanilla");
        Journey replay(restored);
        check(replay.sim.frame==recorded.sim.frame && replay.sim.options.auto_indicators &&
              replay.sim.bus->machine().locals.at("window")==.25f && replay.sim.options.auto_lights && replay.sim.options.auto_heating && replay.sim.options.auto_interior_lights && replay.sim.options.auto_doors &&
              replay.sim.bus->indicator_direction()==0 && recorded.sim.bus->indicator_direction()==0,
              "assist options and indicator cancellation replay deterministically");
        for(bool lights:{false,true}) {
            auto ride=options;
            ride.auto_lights=lights;
            ride.tyre_response=75;
            ride.suspension_response=lights ? 100 : 0;
            ride.passenger_balance=lights ? 0 : 65;
            ride.junction_grades=!lights;
            ride.save=saved.root/"ride.omsi";
            Journey first(ride);
            first.sim.gear(vehicle::Gear::Drive);
            first.sim.action(vehicle::Action::ToggleParkingBrake);
            for(int i=0;i<100;++i) first.step(false,{.throttle=.8f});
            first.save(ride.save);
            check(preview_journey(ride.save).version==16,"response save preview");
            Options resume;
            resume.root=w.root;
            resume.headless=true;
            resume.resume=ride.save;
            prepare_resume(resume);
            Journey second(resume);
            check(resume.auto_lights==lights && resume.tyre_response==75 &&
                  resume.junction_grades==ride.junction_grades &&
                  resume.suspension_response==ride.suspension_response &&
                  resume.passenger_balance==ride.passenger_balance &&
                  second.sim.selection.vehicle.passenger_balance==ride.passenger_balance &&
                  second.sim.selection.vehicle.tyre_response==75 &&
                  second.sim.selection.vehicle.suspension_response==ride.suspension_response,
                  "response save keeps independent lights and vehicle configuration");
            for(int i=0;i<25;++i) {
                first.step(false,{.brake=.6f});
                second.step(false,{.brake=.6f});
            }
            check(first.sim.state().position==second.sim.state().position &&
                  first.sim.state().speed==second.sim.state().speed,"response replay continuation");
        }
    }
    {
        const auto family=vehicles/"Preview";
        fs::create_directories(family);
        for (const auto file : {"test.bus","test.osc","model.cfg"})
            fs::copy_file(vehicles/file,family/file);
        auto setup_options=options;
        setup_options.bus="Preview/test.bus";
        const auto preview_map=w.root/"Maps/Preview";
        const auto tt=preview_map/"TTData";
        const auto write=[](const fs::path& file,std::string_view text) {
            fs::create_directories(file.parent_path());
            std::ofstream(file,std::ios::binary)<<text;
        };
        write(preview_map/"global.cfg","[map]\n0\n0\nroad.map\n[entrypoints]\n1\n"
              "0\n9\n0\n11\n0\n2\n0\n0\n0\n1\n0\nStart\n");
        std::string grid(4+61*61*4,'\0'); grid[0]=60;
        write(preview_map/"road.map.terrain",grid);
        auto water_grid=grid;
        for(std::size_t i=4;i<water_grid.size();i+=4) {
            water_grid[i+2]=char(128);
            water_grid[i+3]=char(63);
        }
        write(preview_map/"road.map.water",water_grid);
        write(w.root/"Splines/road.sli","[path]\n0\n1\n0\n2.7\n0\n");
        write(w.root/"Scenery/stop.sco","[onlyeditor]\n[busstop]\n");
        write(preview_map/"road.map","[version]\n14\n[terrain]\n[water]\n"
              "[spline]\n0\nSplines\\road.sli\n41\n0\n0\n10\n0\n0\n0\n60\n0\n0\n0\n0\n0\n0\n0\n0\n\n"
              "[rule]\n0\nspeedlimit\n48\n0\n"
              "[object]\n0\nScenery\\stop.sco\n42\n12\n15\n0\n0\n0\n0\n7\nWest\n2\n1\n\n25\n1\nA\n"
              "[object]\n0\nScenery\\stop.sco\n43\n12\n55\n0\n0\n0\n0\n7\nEast\n2\n1\n\n25\n1\nA\n");
        write(tt/"Busstops.cfg","[busstop]\nWest\n0\n42\n[busstop]\nEast\n0\n43\n");
        write(tt/"StnLinks.cfg","[stnlink]\n40\n42\n43\n1\n1\n15\n55\n0\n0\n[stnlink_entry]\n41\n0\n0\n60\n");
        write(tt/"Outbound.ttp","[trip]\n\nEast\n9\n[station_typ2]\n42\n[station_typ2]\n43\n[profile]\nDay\n7\n[profile]\nPeak\n10\n");
        write(tt/"9.ttl","[userallowed]\n[newtour]\nA\nTown buses\n31\n[addtrip]\nOutbound\n1\n600\n");
        write(tt/"0-AI.ttl","[newtour]\nA\nTown buses\n31\n[addtrip]\nOutbound\n1\n600\n");
        write(family/"Preview.hof","[name]\nPreview\n");
        write(vehicles/"Alpha"/"Other.bus","[add_camera_driver]\n");
        write(vehicles/"Alpha"/"Test.hof","[name]\nTest\n");
        setup_options.map="Preview";
        setup_options.schedule="0-AI.ttl";
        Setup chooser(sim.content,setup_options,false);
        render::Frame frame;
        frame.width=1152; frame.height=675;
        const auto redraw=[&] {
            frame.ui.items.clear();
            chooser.draw(frame);
        };
        const auto family_order=[&](std::string_view first,std::string_view second) {
            redraw();
            const auto find_last=[&](std::string_view text) {
                return std::find_if(frame.ui.items.rbegin(),frame.ui.items.rend(),
                                    [&](const auto& item){return item.text==text;});
            };
            const auto a=find_last(first), b=find_last(second);
            check(a!=frame.ui.items.rend() && b!=frame.ui.items.rend() && a->y<b->y,
                  "family with a matching map HOF sorts first");
            check(std::ranges::any_of(frame.ui.items,[&](const auto& item){
                return item.kind==render::Overlay::Kind::Triangle && item.x<a->x &&
                       item.x>a->x-25 && std::abs(item.y-a->y-9)<1;
            }),"star beside matching family");
        };
        chooser.move(2); // Start service to Vehicle family
        chooser.accept();
        family_order("Preview","Alpha");
        chooser.move(1);
        check(chooser.leave_page(),"escape cancels dropdown");
        chooser.move(-1);
        chooser.change(1);
        chooser.move(1);
        chooser.accept();
        family_order("Alpha","Preview");
        check(!chooser.click(0,0,1152,675),"click outside dismisses list");
        chooser.move(-1);
        chooser.change(-1);
        chooser.move(2);
        chooser.accept();
        redraw();
        check(std::ranges::count(frame.ui.items,std::string("test"),&render::Overlay::Item::text)==2,
              "map changes and cancelled browsing retain the selected vehicle");
        chooser.accept();
        chooser.move(1);
        chooser.accept();
        redraw();
        check(std::ranges::count(frame.ui.items,std::string("Standard"),&render::Overlay::Item::text)==2,
              "paint dropdown includes the standard livery");
        chooser.accept();
        chooser.move(6);
        chooser.accept();
        chooser.page(1);
        chooser.wheel(1);
        chooser.accept();
        chooser.move(2);
        const auto adjusted=chooser.accept();
        check(adjusted && adjusted->time==std::fmod(setup_options.time+8*900.f,86400.f),
              "keyboard paging and wheel choose a time without changing tabs");
        const auto water=[&] {
            // Boundary strips are clipped, so measure a full interior strip.
            const auto it=std::ranges::max_element(frame.ui.items,{},[](const auto& item){
                return item.color==render::rgb(0x88cbe9)?item.h:0.f;
            });
            check(it!=frame.ui.items.end() && it->color==render::rgb(0x88cbe9),"projected water above terrain");
            return *it;
        };
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        do {
            frame.ui.items.clear();
            chooser.draw(frame);
            if (!chooser.preview_pending()) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        } while (std::chrono::steady_clock::now()<deadline);
        const auto whole=water();
        check(!frame.images.contains(":menu/route-map") && whole.w>390 && whole.w<395 &&
              std::ranges::find(frame.ui.items,std::string("N"),&render::Overlay::Item::text)==frame.ui.items.end(),
              "free drive fits vector map without north indicator");
        for(auto [theme,ground]:{std::pair{1,0x161d30u},{2,0u},{3,0x1b2026u},{0,0xe2e8ecu}}) {
            setup_options.map_theme=theme;
            chooser.preferences(setup_options);
            redraw();
            check(std::ranges::any_of(frame.ui.items,[&](const auto& item){
                return item.w==440 && item.h==440 && item.color==render::rgb(ground);
            }),"selector changes palette without loading another map");
        }
        const auto x=whole.x+10, y=static_cast<float>(frame.height)/2;
        chooser.zoom(2,x,y,frame.width,frame.height);
        redraw();
        const auto zoomed=water();
        check(zoomed.h>whole.h,"wheel zoom projects larger water strips");
        check(!chooser.click(x,y,frame.width,frame.height),"map click does not start journey");
        chooser.hover(x-10,y,frame.width,frame.height);
        chooser.release_map();
        redraw();
        check(water().x<zoomed.x,"map drag pans east");
        const auto line=std::ranges::find(frame.ui.items,std::string("Line"),&render::Overlay::Item::text);
        check(line!=frame.ui.items.end(),"selectable timetable line");
        const float zoom=water().h;
        chooser.click(line->x+300,line->y+5,frame.width,frame.height);
        frame.ui.items.clear(); chooser.draw(frame);
        const auto option=std::ranges::find(frame.ui.items,std::string("9"),&render::Overlay::Item::text);
        check(option!=frame.ui.items.end() && water().h==zoom,
              "line dropdown previews choices without committing a route");
        chooser.click(option->x+4,option->y+4,frame.width,frame.height);
        const auto start=Setup::Clock::now();
        frame.ui.items.clear(); chooser.draw(frame,start);
        check(chooser.preview_animating() && water().h==zoom,"selection begins at the displayed zoom");
        frame.ui.items.clear(); chooser.draw(frame,start+std::chrono::milliseconds(180));
        check(chooser.preview_pending() && std::ranges::any_of(frame.ui.items,[](const auto& item){
            return item.kind==render::Overlay::Kind::Line && item.color==render::rgb(0x356cf3,.5f);
        }),"route fades in while moving");
        frame.ui.items.clear(); chooser.draw(frame,start+std::chrono::milliseconds(400));
        check(!chooser.preview_pending(),"selected route settles and stops requesting frames");
        check(std::ranges::find(frame.ui.items,std::string("START  West"),&render::Overlay::Item::text)!=frame.ui.items.end() &&
              std::ranges::find(frame.ui.items,std::string("END      East"),&render::Overlay::Item::text)!=frame.ui.items.end(),
              "route endpoints are labelled");
        check(std::ranges::any_of(frame.ui.items,[](const auto& item){
            return item.kind==render::Overlay::Kind::Line && item.color==render::rgb(0x356cf3);
        }),"authored route guide is drawn");
        check(std::ranges::none_of(frame.ui.items,[](const auto& item){
            return item.text.find("a line entry already sets the time profile")!=std::string::npos;
        }),"line preview accepts its authored nonzero profile");
        chooser.move(7);
        const auto accepted=chooser.accept();
        check(accepted && platform::path(accepted->schedule).filename()=="9.ttl" &&
              Schedule::load(platform::path(accepted->schedule),accepted->selection).profile==u"Peak",
              "journey uses the same authored line profile as its preview");
        auto stale_clock=*accepted;
        stale_clock.time=600*60+7*60;
        stale_clock.explicit_time=true;
        {
            Setup restart(sim.content,stale_clock,true);
            const auto selected=restart.accept();
            check(selected && selected->time==600*60,"restarting a selected service matches its departure clock");
        }
        {
            Setup explicit_clock(sim.content,stale_clock,false);
            const auto selected=explicit_clock.accept();
            check(selected && selected->time==stale_clock.time,"explicit standalone simulation clock remains selectable");
        }
        {
            Workspace saved;
            write(tt/"Night.ttl","[userallowed]\n[newtour]\nA\nTown buses\n31\n"
                  "[addtrip]\nOutbound\n1\n1425\n[addtrip]\nOutbound\n0\n5\n");
            auto night=*accepted;
            night.schedule="Night.ttl";
            night.selection={};
            night.headless=true;
            night.time=23*3600+54*60;
            night.stop=1;
            night.spawn.reset();
            night.pose=SavedPose{0,0,{12,0,47}};
            night.passenger_factor=0;
            night.save=saved.root/"night.omsi";
            Journey run(night);
            auto& s=run.sim;
            Interface ui(s);
            const auto date=s.state().date;
            const auto position=s.state().position;
            check(s.next_stop_wait()==60.f,"next arrival at 23:55");
            ui.menu=true;
            ui.selected=PauseForm::timetable;
            ui.activate_menu(s);
            check(ui.menu && s.frame==0 && s.state().time==86100 && s.state().position==position,
                  "advance to due time without driving");
            fails([&]{s.continue_trip();},"cannot interrupt an active trip");
            for(int i=0;i<5;++i) run.step(false,{.brake=1});
            check(s.route.at_stop,"night terminal");
            check(s.gear(vehicle::Gear::Drive) && s.action(vehicle::Action::ToggleParkingBrake),
                  "night departure controls");
            for(int i=0;i<500 && !s.route.complete;++i) run.step(false,{.throttle=.65f});
            for(int i=0;i<250 && std::abs(s.state().speed)>.01f;++i) run.step(false,{.brake=1});
            check(s.route.complete && !s.next_stop_wait(),"terminal completed");
            ui.selected=PauseForm::timetable;
            ui.activate_menu(s);
            check(ui.continue_trip && !ui.menu,"offer following trip");
            const auto before=s.state();
            s.continue_trip();
            check(s.options.selection.trip==1 && s.route.index==0 && !s.route.complete &&
                  s.state().position==before.position && s.state().time==before.time &&
                  s.bus->host().schedule->profile==u"Day","continue in place on next authored profile");
            s.advance_clock(*s.next_stop_wait());
            check(std::chrono::sys_days(s.state().date)==std::chrono::sys_days(date)+std::chrono::days{1} &&
                  std::abs(s.state().time-300)<.01f && std::abs(s.bus->host().delay_seconds)<.01f,
                  "midnight preserves service day");
            ui.menu=true;
            ui.selected=PauseForm::minute;
            ui.activate_menu(s);
            check(ui.menu && std::abs(s.state().time-360)<.01f,"repeatable paused minute");
            run.save(night.save);
            Options restore;
            restore.root=w.root;
            restore.resume=night.save;
            restore.headless=true;
            prepare_resume(restore);
            Journey replay(restore);
            check(replay.sim.options.selection.trip==1 && replay.sim.state().date==s.state().date &&
                  replay.sim.state().time==s.state().time,"restore continued trip and skipped time");
            s.route.complete=true;
            fails([&]{s.continue_trip();},"no trip beyond end of tour");
            check(s.route.complete && s.options.selection.trip==1,"failed continuation preserves route");
        }
        for(const bool parked:{false,true}) {
            auto departure=*accepted;
            departure.headless=true;
            Session bus(departure);
            navigation::Driver automatic;
            if(!parked)
                check(bus.action(vehicle::Action::ToggleParkingBrake),"release for AUTO takeover");
            check(bus.state().gear==vehicle::Gear::Neutral && bus.state().parking_brake==parked,
                  "AUTO departure starts in neutral");
            bool selected=false;
            for(int i=0;i<10;++i) {
                const auto before=bus.state();
                const auto controls=automatic.update(bus,tick);
                check(controls.brake==1.f && controls.throttle==0,"full service brake throughout selection");
                if(!before.parking_brake && bus.state().parking_brake)
                    check(before.brake==1.f && std::abs(before.speed)<.05f,"secure only after stopping");
                if(before.gear!=vehicle::Gear::Drive && bus.state().gear==vehicle::Gear::Drive) {
                    check(before.parking_brake && before.brake==1.f && bus.state().parking_brake,
                          "Drive requires both brakes on the preceding tick");
                    selected=true;
                }
                bus.step(controls,true);
                if(selected && !bus.state().parking_brake) break;
            }
            check(selected && bus.state().gear==vehicle::Gear::Drive && !bus.state().parking_brake,
                  "AUTO releases the parking brake after Drive engages");
        }
        for(const bool demand:{false,true}) {
            auto manual_options=*accepted;
            manual_options.headless=true;
            manual_options.auto_doors=false;
            manual_options.map_demand=false;
            manual_options.passenger_factor=demand?500:0;
            Session manual_driver(manual_options);
            const auto *first=manual_driver.route.current();
            check(first && first->located,"manual departure fixture has first stand");
            const auto heading=manual_driver.route.stand_heading();
            const Point3 direction{std::sin(heading),0,std::cos(heading)};
            manual_driver.bus->teleport(first->position-direction*8.f,heading);
            manual_driver.step();
            check(manual_driver.route.at_stop && (!demand || manual_driver.route.waiting()>0),
                  "stationary manual bus observes first berth and authored demand");
            check(manual_driver.gear(vehicle::Gear::Drive) && manual_driver.action(vehicle::Action::ToggleParkingBrake),
                  "manual departure controls available");
            for(int i=0;i<500 && manual_driver.route.index==0;++i)
                manual_driver.step({.throttle=.65f});
            check(manual_driver.route.index==1 && manual_driver.bus->host().next_stop==1 &&
                  manual_driver.route.served_count==unsigned(!demand) && manual_driver.state().door_front<.1f,
                  "closed-door departure advances the cursor and credits only a demand-free call");
        }
        auto door_options=*accepted;
        door_options.headless=true;
        door_options.auto_doors=true;
        door_options.passenger_factor=0;
        Session door_driver(door_options);
        check(door_driver.imperial_speed(),"authored 48 km/h spline rule selects mph");
        door_driver.landscape.authored_speed_limits={{32,50},{48,20},{64,5},{80,1},{25,2}};
        check(door_driver.imperial_speed() && close(door_driver.display_speed(48.f/3.6f),29.8258f),
              "imperial spline limits select mph");
        check(speed_limit_label(door_driver.display_speed(48.f/3.6f))==30 &&
              speed_limit_label(door_driver.display_speed(50.f/3.6f))==30 &&
              speed_limit_label(34.f)==35 && speed_limit_label(35.f)==35 &&
              speed_limit_label(37.5f)==40,
              "speed-limit signs round to nearest five while speed conversion remains precise");
        door_driver.landscape.authored_speed_limits={{30,10},{50,10},{60,5},{80,1}};
        check(!door_driver.imperial_speed(),"metric spline limits select km/h");
        door_driver.bus->machine().locals["elec_busbar_main"]=1;
        const auto *stand=door_driver.route.current();
        check(stand && stand->located,"automatic door fixture has a passenger stand");
        door_driver.bus->teleport(stand->position,door_driver.route.stand_heading());
        bool opened=false;
        for(int i=0;i<400 && door_driver.route.index==0;++i) {
            door_driver.step();
            opened=opened || door_driver.state().door_front>.5f;
        }
        check(opened && door_driver.route.index==1 && door_driver.state().door_front<.1f,
              "automatic doors open at a stopped call and close after passenger exchange");
        chooser.move(-7);
        chooser.change(-1);
        frame.ui.items.clear(); chooser.draw(frame);
        check(chooser.preview_animating(),"deselecting route starts transition");
        frame.ui.items.clear(); chooser.draw(frame,Setup::Clock::now()+std::chrono::seconds(1));
        check(water().w==whole.w,"deselecting route fits whole map again");
        // The next stand belongs to a separate tile while the complete
        // incoming spline is owned by the initial tile, as on BRT Berlin 626.
        write(preview_map/"global.cfg","[map]\n0\n0\nroad.map\n[map]\n0\n1\nstand.map\n[entrypoints]\n1\n"
              "0\n9\n0\n11\n0\n2\n0\n0\n0\n1\n0\nStart\n");
        write(preview_map/"road.map","[version]\n14\n[terrain]\n"
              "[spline]\n0\nSplines\\road.sli\n41\n0\n0\n10\n0\n0\n0\n330\n0\n0\n0\n0\n0\n0\n0\n0\n\n"
              "[object]\n0\nScenery\\stop.sco\n42\n12\n15\n0\n0\n0\n0\n7\nWest\n2\n1\n\n25\n1\nA\n");
        write(preview_map/"stand.map.terrain",grid);
        write(preview_map/"stand.map","[version]\n14\n[terrain]\n"
              "[object]\n0\nScenery\\stop.sco\n43\n12\n15\n0\n0\n0\n0\n7\nEast\n2\n1\n\n25\n1\nA\n");
        write(tt/"Busstops.cfg","[busstop]\nWest\n0\n42\n[busstop]\nEast\n1\n43\n");
        write(tt/"StnLinks.cfg","[stnlink]\n300\n42\n43\n1\n1\n15\n315\n0\n0\n[stnlink_entry]\n41\n0\n0\n330\n");
        auto owner_options=*accepted;
        owner_options.headless=true;
        owner_options.range=80;
        Session owner_driver(owner_options);
        check(!owner_driver.landscape.loaded.contains(1) && owner_driver.route.stands[1].located &&
              owner_driver.route.stands[1].stop.id==43,"route binds an off-screen station tile with no path references");
    }
    const auto& spec=sim.bus->spec();
    const auto wall=[&](std::uint32_t id) {
        const auto pose=sim.state().transform()*Mat4::translation(
            {0,1.5f,spec.centre.z+.5f*spec.size.z+3.f});
        sim.landscape.collision.add_box(0,id,pose,{10,6,.2f});
    };
    wall(1001);
    check(sim.gear(vehicle::Gear::Drive) && sim.action(vehicle::Action::ToggleParkingBrake),
          "collision fixture drive controls");
    const vehicle::Controls throttle{.throttle=1};
    Workspace reports;
    sim.options.route_audit=reports.root/"route.json";
    RouteAudit audit(sim);
    for(int i=0;i<500 && !sim.state().contact;++i) {
        sim.step(throttle);
        audit.observe(sim,false);
    }
    check(sim.state().contact && sim.state().contact->id==1001 &&
          sim.impacts==1 && close(sim.state().speed,0),"manual driving stops at first wall");
    const auto contacts=sim.contact_ticks;
    const auto script_impacts=sim.bus->machine().locals["impacts"];
    const auto blocked=sim.state().distance;
    for(int i=0;i<500 && sim.state().distance<blocked+spec.size.z+1;++i) {
        sim.step(throttle,true);
        audit.observe(sim,true);
        check(!sim.state().contact && !sim.state().trailer_contact &&
              sim.state().impact_speed==0 && sim.state().impact_energy==0 &&
              !sim.state().surface_missing,"AUTO clears contact and retains surface sampling");
    }
    check(sim.state().distance>=blocked+spec.size.z+1 && sim.state().speed>0 &&
          sim.contact_ticks==contacts && sim.impacts==1 &&
          sim.bus->machine().locals["impacts"]==script_impacts &&
          sim.options.collisions && sim.landscape.collision.stats().boxes==1,
          "AUTO passes the wall without contact, impact or preference changes");
    audit.write(sim,"test",false,"frame_limit");
    {
        std::ifstream file(sim.options.route_audit);
        const std::string report{std::istreambuf_iterator<char>(file),{}};
        check(report.contains("\"kind\":\"contact_mps\"") && report.contains("\"kind\":\"auto_overlap\"") &&
              report.contains("\"object\":1001"),"audit observes manual and AUTO wall crossings");
    }
    wall(1002);
    for(int i=0;i<500 && !sim.state().contact;++i) sim.step(throttle);
    check(sim.state().contact && sim.state().contact->id==1002 &&
          sim.impacts==2 && sim.contact_ticks>contacts && close(sim.state().speed,0) &&
          sim.bus->machine().locals["impacts"]==script_impacts+1,
          "manual takeover restores collision response and authored impact trigger");
}

void streamed_regions() {
    Workspace w;
    const auto folder=w.root/"Maps/Test";
    fs::create_directories(folder);
    {
        std::ofstream cfg(folder/"global.cfg");
        cfg<<"[entrypoints]\n1\n-1\n0\n0\n10\n0\n10\n0\n1\n0\n0\n0\nStart\n";
        for (int i=0;i<3;++i)
            cfg<<"[map]\n"<<i<<"\n0\ntile_"<<i<<".map\n";
        cfg<<"[map]\n2\n-1\ntile_3.map\n";
    }
    for (int i=0;i<4;++i) {
        const auto name="tile_"+std::to_string(i)+".map";
        std::ofstream(folder/name)<<"[version]\n14\n[terrain]\n";
        std::ofstream grid(folder/(name+".terrain"),std::ios::binary);
        const auto word=[&](std::uint32_t value) {
            for(int bit=0;bit<32;bit+=8)
                grid.put(static_cast<char>((value>>bit)&255));
        };
        word(60);
        for(int n=0;n<3721;++n)
            word(std::bit_cast<std::uint32_t>(float(10+i)));
    }
    const auto scenery=w.root/"Scenery/Marker";
    fs::create_directories(scenery/"model");
    fs::create_directories(scenery/"Texture");
    {
        // One uncompressed BGR texel in a top-down TGA.
        constexpr unsigned char bytes[]={0,0,2, 0,0,0,0,0, 0,0,0,0, 1,0,1,0,24,32, 36,72,108};
        std::ofstream(scenery/"Texture/Marker.tga",std::ios::binary)
            .write(reinterpret_cast<const char*>(bytes),sizeof(bytes));
    }
    std::ofstream(scenery/"marker.sco")
        <<"[mesh]\nmarker.x\n[matl]\nMarker.tga\n0\n[matl_alpha]\n1\n";
    std::ofstream(scenery/"model/marker.x")<<R"(xof 0302txt 0032
        Mesh marker {
            3; 0;0;0;, 1;0;0;, 0;1;1;;
            1;3;0,1,2;;
            MeshTextureCoords {3;0;0;,1;0;,0;1;;}
            MeshMaterialList {1;1;0;;
                Material {1;1;1;1;; 8; 0;0;0;; 0;0;0;; TextureFilename {"Marker.tga";}}
            }
        }
    )";
    std::ofstream(scenery/"paint.sco")<<"[mesh]\npaint.x\n";
    std::ofstream(scenery/"unlit.sco")<<"[nomaplighting]\n[mesh]\npaint.x\n";
    std::ofstream(scenery/"model/paint.x")<<R"(xof 0302txt 0032
        Mesh paint {3; 0;0;0;, 1;0;0;, 0;0;1;; 1;3;0,2,1;;}
    )";
    std::ofstream(scenery/"building.sco") << "[groups]\n1\nBuildings\n[mesh]\nmarker.x\n";
    std::ofstream(scenery/"house.sco") << "[groups]\n2\nLondon Buildings\nResidential\n[mesh]\nmarker.x\n";
    std::ofstream(scenery/"post.sco") << "[groups]\n1\nLondon Buildings\n[mesh]\nmarker.x\n";
    std::ofstream(scenery/"junction.sco") << "[groups]\n1\nLondon Crossings\n[surface]\n[mesh]\nfacade.x\n";
    std::ofstream(scenery/"model/facade.x")<<R"(xof 0302txt 0032
        Mesh facade {
            4; 0;0;0;, 8;0;0;, 8;6;0;, 0;6;0;;
            2;3;0,1,2;,3;0,2,3;;
        }
    )";
    std::ofstream(scenery/"lamp.sco")
        <<"[mesh]\nmarker.x\n[interiorlight]\nrw_flash\n2\n255\n230\n200\n1\n0\n2\n";
    {
        std::ofstream objects(folder/"tile_0.map",std::ios::app);
        objects<<"[object]\n0\nScenery/Marker/paint.sco\n22\n10\n10\n0.1\n0\n0\n0\n0\n"
               <<"[object]\n0\nScenery/Marker/paint.sco\n23\n10\n10\n4\n0\n0\n0\n0\n"
               <<"[object]\n0\nScenery/Marker/unlit.sco\n24\n10\n10\n0.1\n0\n0\n0\n0\n";
        objects<<"[object]\n0\nScenery/Marker/building.sco\n20\n10\n10\n10\n0\n0\n0\n0\n";
        objects<<"[object]\n0\nScenery/Marker/house.sco\n25\n12\n10\n10\n0\n0\n0\n0\n"
               <<"[object]\n0\nScenery/Marker/post.sco\n26\n14\n10\n10\n0\n0\n0\n0\n";
        objects<<"[object]\n0\nScenery/Marker/marker.sco\n21\n10\n12\n10\n0\n0\n0\n0\n";
    }
    {
        std::ofstream objects(folder/"tile_2.map",std::ios::app);
        objects<<"[object]\n0\nScenery/Marker/junction.sco\n27\n10\n10\n12\n0\n0\n0\n0\n";
        for(int i=0;i<2;++i)
            objects<<"[object]\n"<<i<<"\nScenery/Marker/marker.sco\n"<<10+i
                   <<"\n"<<10+i<<"\n10\n12\n0\n0\n0\n0\n";
        for(int i=0;i<2;++i)
            objects<<"[object]\n0\nScenery/Marker/lamp.sco\n"<<12+i
                   <<"\n"<<12+i<<"\n10\n12\n0\n0\n0\n0\n";
    }
    Content content(w.root);
    assets::Library library(content);
    Selection selection;
    selection.map=folder;
    Options options;
    options.range=80;
    options.collisions=false;
    options.shadows=false;
    options.standins=false;
    Landscape scene(content,selection,options,library);
    scene.stream({10,10,10});
    check(scene.loaded.size()==1 && scene.loaded.contains(0),
          "initial demand loads only the nearby region");
    const auto& initial=scene.loaded.at(0);
    for(unsigned id : {21u,22u,23u,24u}) {
        const auto draw=std::ranges::find(initial.geometry,id,&render::Draw::placement);
        check(draw!=initial.geometry.end() && draw->source.layer==render::Layer::Scenery &&
              draw->ground==(id==22) && (id!=22 || !draw->casts_shadow),
              "only flush, flat scenery receiving map light uses ground shading");
    }
    check(initial.tile.surfaces.size()==0,"paint never adds a physical road surface");
    check(scene.loaded.at(0).buildings.size()==2 &&
          close(scene.loaded.at(0).buildings.front().maximum-scene.loaded.at(0).buildings.front().minimum,{1,1,1}),
          "minimap bounds include building classification and exclude generic scenery");
    options.tile_lookahead=true;
    for(int x=50;x<=370;x+=40)
        scene.stream({float(x),11,10});
    check(scene.loaded.contains(1) && !scene.loaded.contains(2) && !scene.loaded.contains(3),
          "speculative tiles are not visible before demand");
    const auto revision=scene.revision;
    scene.anticipate({388,11,10},assets::Season::Summer);
    render::Frame offered;
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(offered.upcoming.empty() && std::chrono::steady_clock::now()<deadline) {
        scene.upcoming_images(offered,assets::Season::Winter);
        check(offered.upcoming.empty(),"upcoming pixels stay with the decoded season");
        scene.upcoming_images(offered,assets::Season::Summer);
        std::this_thread::yield();
    }
    check(offered.upcoming.size()==1 &&
          offered.upcoming[0].file.filename()=="Marker.tga" &&
          !offered.upcoming[0].linear &&
          offered.upcoming[0].pixels->rgba==std::vector<std::uint8_t>{108,72,36,255},
          "prepared file has real pixels before either region publishes");
    scene.stream({410,11,10});
    scene.anticipate({481,11,10},assets::Season::Summer);
    check(scene.revision==revision && !scene.loaded.contains(2) && !scene.loaded.contains(3),
          "waiting for prefetch does not publish either tile");
    scene.stream({485,11,10});
    check(scene.loaded.contains(2) && scene.loaded.contains(3) && scene.revision==revision+1,
          "adjacent tiles publish together on demand");
    const auto& preview=offered.upcoming.front();
    check(scene.image(preview.file,assets::Season::Summer)==preview.pixels,
          "published color and speculative upload use the same decoded image");
    const auto adjacent=scene.sample(605,-10);
    check(adjacent && close(adjacent->elevation,13.f),"adjacent terrain uses the correct reader");
    const auto &region=scene.loaded.at(2);
    check(region.buildings.size()==1 &&
          close(region.buildings.front().maximum-region.buildings.front().minimum,{8,6,2}),
          "two facade triangles on a junction form one narrow minimap wall");
    render::Frame hints;
    scene.upcoming_images(hints,assets::Season::Summer);
    check(region.animated.size()==2 && region.animated_images.size()==1 &&
          hints.upcoming.size()==1 && !hints.upcoming.front().pixels &&
          hints.upcoming.front().file==preview.file,
          "shared animated images are hinted from the default sample without new draws");
    std::vector<const render::Draw*> markers;
    for (const auto &draw : region.geometry)
        if (draw.source.layer==render::Layer::Scenery)
            markers.push_back(&draw);
    check(markers.size()==2 && markers[0]->mesh==markers[1]->mesh &&
          markers[0]->shared_materials &&
          markers[0]->shared_materials==markers[1]->shared_materials &&
          markers[0]->material(0).alpha_test,
          "repeated streamed models share immutable material snapshots");
    render::Frame detail;
    detail.camera.position={605,12,10};
    options.max_complexity=0;
    scene.render_static(detail);
    check(std::count_if(detail.draws.begin(),detail.draws.end(),[](const auto& draw) {
        return draw.source.layer==render::Layer::Scenery;
    })==1 && region.geometry.size()>=3,"scenery complexity filters visual draws without unloading region");
    options.max_complexity=5;
    detail.draws.clear();
    scene.render_static(detail);
    check(std::count_if(detail.draws.begin(),detail.draws.end(),[](const auto& draw) {
        return draw.source.layer==render::Layer::Scenery;
    })==2,"all authored complexity levels restored");
    Landscape::StaticDraws reuse;
    render::Frame retained;
    retained.camera=detail.camera;
    scene.render_static(retained,&reuse);
    const auto matches=[&] {
        if(retained.draws.size()!=detail.draws.size() || retained.images!=detail.images)
            return false;
        for(std::size_t i=0;i<retained.draws.size();++i) {
            const auto& a=retained.draws[i];
            const auto& b=detail.draws[i];
            if(a.mesh!=b.mesh || a.world.m!=b.world.m || a.source.id!=b.source.id ||
               a.source.layer!=b.source.layer || a.shared_materials!=b.shared_materials ||
               a.ground_light!=b.ground_light)
                return false;
        }
        return true;
    };
    check(matches(),"retained static prefix matches independent frame");
    retained.draws.emplace_back(); // previous frame's dynamic suffix
    const auto* storage=retained.draws.data();
    retained.images.clear();
    scene.render_static(retained,&reuse);
    check(matches() && retained.draws.data()==storage,
          "unchanged scenery retains its ordered draw storage and removes dynamic suffix");
    const auto static_count=reuse.count;
    retained.draws.emplace_back().placement=42;
    retained.draws.emplace_back().placement=43;
    reuse.animated_count=1;
    scene.render_static(retained,&reuse);
    check(reuse.count==static_count && retained.draws.size()==static_count+1 &&
          retained.draws.back().placement==42,"only the requested animated range survives after the static prefix");
    retained.draws.pop_back();
    scene.render_static(retained,&reuse);
    check(!reuse.animated_count && matches(),"an incomplete animated range cannot be reused");
    retained.draws.emplace_back().placement=44;
    reuse.animated_count=1;
    retained.camera.position={10000,12,10};
    retained.images.clear();
    scene.render_static(retained,&reuse);
    check(retained.draws.empty() && retained.images.empty() && !reuse.animated_count,
          "camera range invalidates the prefix without a streaming revision");
    retained.camera=detail.camera;
    scene.render_static(retained,&reuse);
    check(matches(),"returning to prior camera range restores matching scenery");
    options.max_complexity=0;
    retained.images.clear();
    scene.render_static(retained,&reuse);
    check(std::count_if(retained.draws.begin(),retained.draws.end(),[](const auto& draw) {
        return draw.source.layer==render::Layer::Scenery;
    })==1,"live complexity invalidates static prefix");
    options.max_complexity=5;
    retained.images.clear();
    scene.render_static(retained,&reuse);
    check(matches(),"live complexity restores original ordered prefix");
    const auto height=scene.sample(605,10);
    check(height && close(height->elevation,12.f),
          "prefetched region retains its terrain");
    scene.stream({10,10,10});
    check(scene.loaded.contains(0) && !scene.loaded.contains(2) && !scene.loaded.contains(3),
          "teleport retires the previously streamed region");
    retained.images.clear();
    scene.render_static(retained,&reuse);
    detail.draws.clear();
    detail.images.clear();
    scene.render_static(detail);
    check(matches(),"streaming revision invalidates retired geometry and ground maps");
}

void initial_framing() {
    const std::array<FramingBox,1> box{{{Mat4{},{2.f,3.f,8.f}}}};
    std::array<render::Camera,2> candidates;
    for(std::size_t i=0;i<candidates.size();++i) {
        auto& c=candidates[i];
        c.position={i?-6.f:6.f,2.f,11.f};
        c.forward=normalized(-c.position);
        c.vertical_fov=43;
    }
    auto plane=std::make_shared<Mesh>();
    plane->vertices={{{-1.99f,-3,0},{},0,0},{{1.99f,-3,0},{},0,0},
                     {{1.99f,3,0},{},0,0},{{-1.99f,3,0},{},0,0}};
    plane->materials.resize(1);
    plane->indices={0,1,2,0,2,3};
    plane->parts={{0,6,0}};
    render::Draw draw;
    draw.mesh=plane;
    std::array<const render::Draw*,1> scenery{&draw};
    draw.world=Mat4::translation({3,1,6});
    check(exterior_choice(candidates,box,scenery)==1,"choose unobstructed opposite side");
    draw.world=Mat4::translation({3.65f,1,6})*Mat4::scale({.029f,1,1});
    check(exterior_choice(candidates,box,scenery)==1,"avoid a narrow post obscuring the side");
    draw.world=Mat4::translation({-3,1,6});
    check(exterior_choice(candidates,box,scenery)==0,"keep clear requested angle");
    draw.world=Mat4::translation({-2,1,-6});
    check(exterior_choice(candidates,box,scenery)==0,"ignore a wall behind the bus");
    draw.world=Mat4::translation({3,1,6});
    draw.overrides=plane->materials;
    draw.overrides[0].blend=true;
    draw.overrides[0].diffuse[3]=.07f;
    check(exterior_choice(candidates,box,scenery)==0,"ignore clear glazing");
    draw.overrides[0].blend=false;
    draw.overrides[0].alpha_test=true;
    check(exterior_choice(candidates,box,scenery)==0,"ignore uniformly discarded cutouts");
    draw.overrides[0].diffuse[3]=1;
    check(exterior_choice(candidates,box,scenery)==1,"avoid dense foliage");
    const auto transparent=[](const Material&,float,float){return 0.f;};
    check(exterior_choice(candidates,box,scenery,transparent)==0,"see through clear patches in a tree card");
    const auto opaque=[](const Material&,float,float){return 1.f;};
    check(exterior_choice(candidates,box,scenery,opaque)==1,"opaque cutout affects exterior framing");
    const auto ref=[](const Material&,float,float){return 128.f/255;};
    const auto above=[](const Material&,float,float){return 129.f/255;};
    check(exterior_choice(candidates,box,scenery,ref)==0 && exterior_choice(candidates,box,scenery,above)==1,
          "cutout visibility is strictly greater than the byte reference");
    auto& address=draw.bindings.emplace_back();
    address.v_offset=-2;
    address.border=std::array<std::uint8_t,4>{255,255,255,0};
    check(exterior_choice(candidates,box,scenery,opaque)==0,"rolled clear border follows UV shift");
    (*address.border)[3]=255;
    check(exterior_choice(candidates,box,scenery,transparent)==1,"opaque border blocks framing");
    address.v_offset=0;
    address.transparency="mask";
    const auto mask=[](const Material& m,float,float){return m.texture=="mask"?1.f:0.f;};
    check(exterior_choice(candidates,box,scenery,mask)==1,"framing uses dedicated alpha map");
    draw.bindings.clear();
    draw.overrides[0].diffuse[3]=128.f/255;
    check(exterior_choice(candidates,box,scenery)==0,"discard uniform cutout at the exact reference");
    check(exterior_choice(candidates,box,{})==0,"empty scene keeps default angle");
}

void body_geometry() {
    vehicle::Spec spec;
    fails([&]{VehicleBody(spec,nullptr,0,1);},"empty vehicle size");
    spec.size={2.48f,2.62f,11.5f};
    spec.centre={0,1.6f,0};
    spec.axles={{2.7f,2.04f,1.f},{-3.5f,1.94f,1.f}};
    spec.coupling_back=Point3{0,.4f,-6.f};
    spec.coupling_front=Point3{0,.4f,6.f};
    passengers::Layout layout;
    layout.points={{1,.41f,4.4f},{1,.41f,4.0f},{1,.41f,-.5f}};
    layout.entries={{0,true},{1,true}};
    layout.exits={{2,false}};
    layout.seats.push_back({{-.67f,.85f,-.4f},.41f});
    VehicleBody head(spec,&layout,0,2),tail(spec,nullptr,1,2);
    vehicle::State state;
    state.line="36";
    state.destination="Brücke";
    const auto text=VehicleBody::text(state,"456");
    check(text.at("destination")==u"36   Brücke" && text.at("number")==u"456","body destination text");
    const auto rest=head.instances(state);
    auto powered=state;
    powered.traction_ready=true;
    powered.engine_on=false;
    powered.headlights=false;
    bool lit_switch=false,lit_gauge=false;
    for(const auto& item:head.instances(powered)) for(const auto& mat:item.materials) {
        if(item.mouse_event=="@engine" && mat.name=="switch_led" && mat.emissive.y>.9f) lit_switch=true;
        if(mat.name=="gauge" && mat.emissive.y>.18f && mat.emissive.y<.3f) lit_gauge=true;
    }
    check(lit_gauge && lit_switch,"electric traction lights instruments at zero shaft RPM");
    state.door_front=1;
    state.steer=.7f;
    state.speed_kmh=42;
    state.headlights=true;
    state.throttle=.5f;
    state.distance=11.25;
    const auto moving=head.instances(state);
    check(moving.size()==rest.size() && rest.size()>=20 && !tail.instances(state).empty(),"articulated substitute parts");
    std::size_t controls=0,animated=0,signs=0,glass_panels=0,backlit=0;
    std::vector<Clickable> buttons;
    bool wheel=false;
    for(std::size_t i=0;i<moving.size();++i) {
        const auto& object=moving[i];
        const auto& mesh=*object.mesh;
        check(!mesh.indices.empty() && object.mesh==rest[i].mesh,"immutable substitute mesh");
        if(object.transform.m!=rest[i].transform.m) ++animated;
        if(!object.mouse_event.empty()) {
            ++controls;
            buttons.push_back({object.mesh,object.transform,object.mouse_event});
        }
        if(rest[i].transform.m==head.steering_pose().m) {
            wheel=true;
            check(object.transform.m!=rest[i].transform.m && close(VehicleBody::steering_radius,.206f) &&
                  close(head.steering_pose().vector({0,1,0}),Point3{0,std::cos(.49f),std::sin(.49f)}),
                  "driver hand pose shares wheel mount");
        }
        for(const auto& section:mesh.parts) {
            const auto& material=mesh.materials.at(section.material);
            if(material.texture!=assets::instruments_texture) continue;
            if(material.name=="gauge" || material.name=="keyface") {
                ++backlit;
                const auto idle=rest[i].materials.at(section.material).emissive;
                const auto active=object.materials.at(section.material).emissive;
                check(active.y>.45f && active.y>idle.y,"headlight circuit backlighting");
            }
            for(std::size_t j=0;j<section.index_count;++j) {
                const auto& vertex=mesh.vertices.at(mesh.indices.at(section.first_index+j));
                check(vertex.u>0 && vertex.u<1 && vertex.v>0 && vertex.v<1,"fitted instrument UV");
            }
        }
        for(std::size_t j=0;j<object.bindings.size();++j) {
            const auto& link=object.bindings[j];
            if(link.text_index<0) continue;
            const auto& m=mesh.materials.at(j);
            check(!link.depth_write && m.blend && !m.alpha_test,"lettering blends over opaque backing");
            const auto slot=static_cast<std::size_t>(link.text_index);
            check(slot<head.info().text_textures.size() && m.name==head.info().text_textures[slot].variable,
                  "sign texture index");
            ++signs;
        }
        for (const auto& part:mesh.parts) if (mesh.materials.at(part.material).name.starts_with("reflexion")) {
            float a=1,b=0;
            for (std::size_t j=0;j<part.index_count;++j) {
                const auto& vertex=mesh.vertices.at(mesh.indices.at(part.first_index+j));
                a=std::min(a,vertex.u);
                b=std::max(b,vertex.u);
            }
            check(close(a+b,1) && b-a<.57f && b-a>.4f,"generated side mirror centred crop");
            ++glass_panels;
        }
        for(auto index:mesh.indices) check(index<mesh.vertices.size(),"body index bounds");
        for(const auto& v:mesh.vertices) {
            check(std::isfinite(length(object.transform.point(v.position))) && close(length(v.normal),1.f),
                  "body vertex and normal");
        }
        for(auto& part:mesh.parts) check(part.material<mesh.materials.size() &&
                part.first_index+part.index_count<=mesh.indices.size(),"body material and range");
    }
    check(glass_panels==2,"generated exterior mirrors");
    check(wheel && backlit==10,"wheel and nine keys plus instrument panel");
    render::Camera eye;
    eye.position={-.62f,1.78f,4.61f};
    for(const auto& button:buttons) {
        const auto& mesh=*button.mesh;
        Point3 center{};
        for(const auto& v:mesh.vertices) center=center+v.position;
        center=center/static_cast<float>(mesh.vertices.size());
        eye.forward=normalized(center-eye.position);
        check(intersect(eye,buttons,0,0)==button.event,"fitted key reach");
    }
    check(controls==9 && animated>=9 && signs>=2,"animated and interactive substitute controls");
    const auto sweep=head.instances(state,{{"wiperpos",1}});
    const auto single=head.instances(state,{{"wiperpos_2",.5f}});
    std::size_t blades=0,one_blade=0,lit=0;
    for(std::size_t i=0;i<sweep.size();++i) {
        blades+=sweep[i].transform.m!=moving[i].transform.m;
        one_blade+=single[i].transform.m!=moving[i].transform.m;
        for(const auto& m:sweep[i].materials)
            lit+=m.name=="switch_led" && length(m.emissive)>.5f;
    }
    check(blades==2 && one_blade==1 && lit>=4,"shared and split blade drives and annunciators");
    using Fit=VehicleBody::Fit;
    assets::ModelInfo model;
    auto bits=std::make_shared<Mesh>();
    bits->vertices={{{-.48f,0,0},{},0,0},{{.48f,.17f,2.74f},{},0,0}};
    std::vector<assets::Instance> fragments(1);
    fragments[0].mesh=bits;
    auto select=[&](std::size_t failed) {return VehicleBody::select(model,spec.size,fragments,failed);};
    check(select(4)==Fit::Original && select(140)==Fit::Generated,"fragmentary instrument-only cab");
    fragments[0].mouse_event="test_button";
    check(select(140)==Fit::Original,"preserve any working source controls");
    fragments[0].mouse_event.clear();
    bits->vertices={{{-1.2f,.35f,-5.45f},{},0,0},{{1.2f,3,5.54f},{},0,0}};
    check(select(140)==Fit::Original,"unknown shell remains authored");
    for(const auto fit:{Fit::LowFloor,Fit::HighFloor}) {
        model.source=fit==Fit::LowFloor?"Vehicles/HH109_Stadtbus_HHA/test.bus":"Vehicles/MB_O305/test.bus";
        spec.size.z=fit==Fit::LowFloor?11.95f:11.46f;
        check(select(140)==fit && select(1)==Fit::Original,"shell and failure threshold");
        VehicleBody fill(spec,&layout,0,1,fit);
        check(fill.hybrid() && fill.selection()==fit,"hybrid profile");
        std::size_t clickable=0,windows=0,destinations=0;
        for(const auto& piece:fill.instances(state)) {
            clickable+=!piece.mouse_event.empty();
            for(const auto& mat:piece.mesh->materials) windows+=mat.blend && mat.double_sided;
            for(std::size_t j=0;j<piece.bindings.size();++j) if(piece.bindings[j].text_index==0) {
                const auto& mat=piece.mesh->materials.at(j);
                check(mat.name=="destination" && mat.blend && !mat.alpha_test && !piece.bindings[j].depth_write,
                      "hybrid signs keep filtered glyph coverage");
                ++destinations;
            }
            for(const auto& v:piece.mesh->vertices)
                check(std::isfinite(length(piece.transform.point(v.position))) && close(length(v.normal),1),
                      "hybrid vertices and normals");
        }
        check(clickable==9 && windows>=6 && destinations>=1,"hybrid cabin fittings");
    }
}
}

// Verify the installed roster, actual authored free-texture bindings and
// atlas conversion without changing the content or requiring a display.
void kowloon_signs(const fs::path& root) {
    Options options;
    options.root=root;
    options.map="HK West Kowloon";
    options.bus="Vehicles/Dennis_Eniro500/ATE_MKI_voith.bus";
    options.hof="Vehicles/Dennis_Enviro500MMC/HK West Kowloon.hof";
    options.schedule="none";
    options.spawn=6;
    options.range=150;
    options.cars=options.walkers=options.trains=0;
    options.buses=1;
    options.headless=true;
    options.inspect_frame=true;
    options.time=21*3600;
    Session sim(options);
    Fleet fleet(sim);
    Displays displays(sim.library);
    const auto inspect=[&](const std::string& line,const std::string& destination,const std::string& group) {
        ScheduledBus bus;
        bus.id=123;
        bus.line=line; bus.destination=destination; bus.group=group;
        bus.trip_name=destination;
        auto& unit=fleet.update(bus,0,true);
        check(bool(unit.model),"Kowloon scheduled model");
        const auto sign=unit.signs.find("rollband_tex_v");
        check(sign!=unit.signs.end() && !sign->second.empty(),"authored scheduled destination texture");
        const auto path=sim.library.texture(unit.model->info().source,platform::path(to_utf8(sign->second)));
        check(!path.empty(),"installed scheduled destination bitmap");
        render::Frame frame;
        std::size_t boards=0;
        for(const auto& part:unit.model->instances(unit.variables,1,assets::View::AI)) {
            render::Draw draw;
            draw.mesh=part.mesh; draw.overrides=part.materials; draw.bindings=part.bindings;
            displays.apply(frame,draw,unit.model->info(),"service123",unit.signs,unit.scripts);
            for(std::size_t i=0;i<draw.bindings.size();++i)
                if(draw.bindings[i].texture_variable=="rollband_tex_v") {
                    ++boards;
                    const auto image=frame.images.at(draw.material(i).texture);
                    check(image->width==675 && image->height==136,"installed legacy Enviro sign atlas");
                }
        }
        check(boards>=2,"front and supplementary destination boards");
        std::cout<<line<<" "<<destination<<": "<<boards<<" compatible boards\n";
    };
    inspect("8P","8P Tsim Sha Tsui (Circular)","HKWK KMB_8A_8P AVBE");
    inspect("8P","8P Laguna Verde","HKWK KMB_8A_8P AVBE");
    inspect("6","6 Star Ferry","HKWK KMB_6_6A ATENU");
}

int main(int argc, char** argv) try {
    if(argc==3 && std::string_view(argv[1])=="--metar") {
        const auto report=platform::metar_report(argv[2]);
        std::cout<<decode_metar(argv[2],report,std::chrono::system_clock::now()).encode()<<'\n';
        return 0;
    }
    if(argc==3 && std::string_view(argv[1])=="--kowloon-signs") {kowloon_signs(platform::path(argv[2]));return 0;}
    if(argc==3 && std::string_view(argv[1])=="--remote-bus") {installed_remote_bus(platform::path(argv[2]));return 0;}
    if (argc == 2 && std::string_view(argv[1]) == "--launcher-menu") {
        launcher_menu();
        std::cout<<"Windows launcher main menu passed\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--route-preview") {
        automatic_contacts();
        std::cout<<"Route preview and host contact fixture passed\n";
        return 0;
    }
    if (argc == 4 && std::string_view(argv[1]) == "--map-audit") {
        const Content content(platform::path(argv[2]));
        const auto report=audit_map(content,content.require("maps",platform::path(argv[3])));
        for (std::size_t i=0;i<report.counts.size();++i)
            std::cout<<audit_labels[i]<<": "<<report.counts[i].total<<" total, "<<report.counts[i].missing<<" missing\n";
        for (const auto& issue:report.missing) std::cout<<"Missing: "<<issue<<'\n';
        for (const auto& issue:report.warnings) std::cout<<"Warning: "<<issue<<'\n';
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--map-audit") {
        map_asset_audit();
        startup_menu();
        std::cout<<"Map asset audit and startup menu passed\n";
        return 0;
    }
    filesystem();
    logging();
    text_filtering();
    hanover_sign_layout();
    setting_profiles();
    map_asset_audit();
    startup_menu();
    weather_profiles();
    test_image_list();
    test_daytime();
    parsing();
    frame_math();
    landscape_geometry();
    fleet_rosters();
    scenery_frusta();
    multiplayer_motion();
    automatic_contacts();
    streamed_regions();
    initial_framing();
    body_geometry();
    std::cout<<"Native host paths, CLI, commands, scene, cameras, terrain and picking passed\n";
} catch(const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
