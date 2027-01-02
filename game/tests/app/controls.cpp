#include "platform/platform.hpp"
#include "rig.hpp"
#include "render/backend.hpp"
#include "render/capture.hpp"
#include "app/setup.hpp"
#include "app/user_files.hpp"
#include "app/hud/editor_layout.hpp"
#include "tutorial/course.hpp"

namespace {
using namespace openbus::test;

struct Tester:Rig {
    using Rig::Rig;
    void verify_input() {
        key(SDL_SCANCODE_F1);
        advance(10);
        check(sim.frame==0 && ui.help,"help should stop simulation");
        key(SDL_SCANCODE_TAB);
        const auto help=draw(800,480);
        check(ui.equipment_help && sim.frame==0 && std::any_of(help.ui.items.begin(),help.ui.items.end(),
              [](const auto& item){return item.text=="Cab equipment";}),"equipment help");
        key(SDL_SCANCODE_TAB);
        check(!ui.equipment_help,"back to driving controls");
        click(300,100);
        check(!ui.frozen(),"close help");
        key(SDL_SCANCODE_P);advance(10);
        check(sim.frame==0 && ui.paused,"pause should stop simulation");
        const auto previous_view=scene.cameras.view;
        key(SDL_SCANCODE_F6);
        const auto position=draw().camera.position;
        scene.cameras.fly({0,1,0},.5f,10,false);
        advance(10);
        const auto flying=draw(800,480);
        check(ui.paused && sim.frame==0 && scene.cameras.view==View::Free &&
              std::abs(flying.camera.position.y-position.y-5)<.001f &&
              std::ranges::any_of(flying.ui.items,[](const auto& item) {
                  return item.text.contains("Return") && item.y>400;
              }),"paused free camera moves without ticking and keeps the centre clear");
        key(SDL_SCANCODE_F6);
        check(ui.paused && scene.cameras.view==previous_view,"toggle returns without unpausing");
        key(SDL_SCANCODE_P);
        key(SDL_SCANCODE_F2);
        auto view=draw();
        check(!view.mirrors.empty() && view.mirrors.size()<=3 && !scene.visible_glass().empty() &&
              scene.interaction_count()>40 && !view.images.empty(),"cab view content");
        const auto yaw=scene.cameras.yaw;
        scene.cameras.rotate(3.14159265f,0);
        check(draw().mirrors.empty() && scene.visible_glass().empty(),"looking away releases the mirror camera and HUD bounds");
        scene.cameras.yaw=yaw;
        key(SDL_SCANCODE_F3);
        check(scene.cameras.view==View::Exterior,"exterior");
        const auto driver_indices=[](const render::Frame& frame) {
            std::size_t indices=0;
            for (const auto& part:frame.draws)
                if(part.source.layer==render::Layer::Drivers && part.source.parent==render::Layer::Player)
                    indices+=part.mesh->indices.size();
            return indices;
        };
        const auto original_distance=scene.cameras.distance;
        scene.cameras.distance=4;
        const auto close_driver=driver_indices(draw());
        scene.cameras.distance=65;
        check(close_driver && driver_indices(draw())==close_driver,"player driver keeps near geometry at distance");
        sim.options.player_driver=false;
        check(!driver_indices(draw()),"exterior player driver hidden");
        sim.options.player_driver=true;
        scene.cameras.distance=original_distance;
        key(SDL_SCANCODE_TAB);
        check(scene.cameras.view==View::Cab,"tab");
        key(SDL_SCANCODE_F4);
        check(scene.cameras.view==View::Passenger,"passenger");
        key(SDL_SCANCODE_F5);
        check(scene.cameras.view==View::Map,"map");
        const auto old=scene.cameras.camera(sim,1).position;
        scene.cameras.rotate(.2f,.15f);
        auto moved=scene.cameras.camera(sim,1).position;
        check(moved.x<old.x && moved.z>old.z,"map drag");
        key(SDL_SCANCODE_C);
        check(length(old-scene.cameras.camera(sim,1).position)<.0001f,"map centre");
        key(SDL_SCANCODE_F6);
        check(scene.cameras.view==View::Free,"free");
        check(ui.aids && !draw().ui.items.empty(),"driving overlay enabled by default");
        sim.options.minimap_3d=false; // Check the top-down distance scale.
        sim.options.benchmark.sweep_seconds=600;
        Interface sweep(sim);
        check(sweep.aids,"benchmark starts with driving aids");
        auto sweep_frame=scene.build(1152,675);
        sweep.draw(sweep_frame,sim,scene);
        check(std::any_of(sweep_frame.ui.items.begin(),sweep_frame.ui.items.end(),[](const auto& item) {
            return item.text=="km/h";
        }),"benchmark displays speed");
        check(std::any_of(sweep_frame.ui.items.begin(),sweep_frame.ui.items.end(),[](const auto& item) {
            return item.text=="100 m";
        }),"benchmark displays minimap");
        sim.options.benchmark.sweep_seconds=0;
        sim.options.driving_aids=true;
        Interface fixed(sim);
        check(fixed.aids,"explicit driving aids outside a sweep");
        key(SDL_SCANCODE_F8);
        check(!ui.aids,"hide default overlay");
        key(SDL_SCANCODE_F8);
        const auto aids=draw();
        check(ui.aids && sim.options.ui && !aids.ui.items.empty(),"optional driving aids");
        check(std::any_of(aids.ui.items.begin(),aids.ui.items.end(),[&](const auto& item) {
            return item.text==sim.state().line && item.x>900 && item.y>450 &&
                   std::abs(item.rotation)>1.f;
        }),"minimap shows rotated player bus line inside marker");
        const auto filled_arrow=[](const render::Frame& frame) {
            return std::ranges::any_of(frame.ui.items,[](const auto& item) {
                return item.kind==render::Overlay::Kind::Triangle && item.color==render::rgb(0xffffff) &&
                       item.x>900 && item.y>450 && item.y<item.h && item.y<item.third.z &&
                       item.w>item.x && item.third.x<item.x;
            });
        };
        check(filled_arrow(aids),"top-down bus nose uses a solid white triangle");
        check(std::any_of(aids.ui.items.begin(),aids.ui.items.end(),[](const auto& item) {
            return item.text=="Next stop arrival";
        }),"HUD shows scheduled arrival difference");
        auto& region=sim.landscape.loaded.begin()->second;
        auto& paths=region.tile.paths;
        const auto origin=sim.state().position-region.origin;
        world::Path distant;
        distant.points={origin+Point3{300,0,300},origin+Point3{400,0,300}};
        paths.push_back(distant);
        ++sim.landscape.revision;
        const auto far=draw();
        const auto lines=[](const auto& frame) {
            return std::ranges::count_if(frame.ui.items,[](const auto& item) {
                return item.kind==render::Overlay::Kind::Line;
            });
        };
        check(lines(far)==lines(aids),"off-map minimap path contributes no strokes");
        paths.back().points={origin+Point3{-300,0,0},origin+Point3{300,0,0}};
        ++sim.landscape.revision;
        const auto crossing=draw();
        check(lines(crossing)==lines(aids)+2,"road crossing the minimap retains both clipped strokes");
        // A joined road and its individual segments must project identically,
        // even when one shared endpoint is behind the perspective camera.
        const auto offset=[&](float x,float z) {
            return origin+sim.state().transform().vector({x,0,z});
        };
        const std::array bend{offset(-300,20),offset(-24,12),offset(3,6),
                              offset(20,-130),offset(42,15),offset(300,25)};
        const auto strokes=[](const auto& frame) {
            std::vector<render::Overlay::Item> result;
            for(const auto& item:frame.ui.items)
                if(item.kind==render::Overlay::Kind::Line) result.push_back(item);
            return result;
        };
        for(const bool tilted:{false,true}) {
            sim.options.minimap_3d=tilted;
            paths.emplace_back().points.assign(bend.begin(),bend.end());
            ++sim.landscape.revision;
            const auto joined=strokes(draw());
            paths.pop_back();
            const auto original=paths.size();
            for(std::size_t i=1;i<bend.size();++i)
                paths.emplace_back().points={bend[i-1],bend[i]};
            ++sim.landscape.revision;
            const auto split=strokes(draw());
            check((tilted || std::ssize(joined)==lines(crossing)+10) &&
                  std::ranges::equal(joined,split,[](const auto& a,const auto& b) {
                      return a.x==b.x && a.y==b.y && a.w==b.w && a.h==b.h &&
                             a.weight==b.weight && a.color==b.color &&
                             a.text.empty() && a.texture.empty();
                  }),"joined road preserves both strokes and clipped endpoints in order");
            paths.resize(original);
            ++sim.landscape.revision;
        }
        sim.options.minimap_3d=false;
        sim.options.baked_minimap=true;
        const auto baked=draw();
        const auto& roads=baked.images.at(":map/roads");
        check(lines(baked)<lines(crossing) && roads && roads==draw().images.at(":map/roads"),
              "baked road layer reused while vehicle markers remain live");
        check(std::ranges::any_of(baked.ui.items,[&](const auto& item) {
            return item.text==sim.state().line && item.x>900 && item.y>450;
        }),"baked map keeps the live route number");
        auto& map_item=sim.options.hud.at(3);
        map_item.width=216;
        map_item.height=144;
        const auto wide=draw();
        check(wide.images.at(":map/roads")==roads &&
              std::ranges::any_of(wide.ui.items,[](const auto& item) {
                  return item.tile_uv!=std::array<float,4>{} &&
                         std::abs(item.w/item.h-196.f/124)<.001f;
              }),"rectangular map retains baked roads and independent clipping bounds");
        map_item.width=440;
        check(!draw().images.contains(":map/roads"),"oversize map uses live roads beyond baked coverage");
        map_item.width=224;
        map_item.height=160;
        const auto here=sim.state().position;
        auto& leg=sim.route.lines.emplace_back(65,here+Point3{-300,0,0});
        ++sim.route.line_revision;
        check(lines(draw())==lines(baked),"distant route contributes no strokes");
        // The only visible segments straddle the boundary between stretches.
        leg[32]=here+Point3{300,0,0};
        ++sim.route.line_revision;
        const auto rebound=draw();
        check(lines(rebound)==lines(baked)+2 && roads==rebound.images.at(":map/roads"),
              "live route crosses a stretch boundary without replacing the road tile");
        sim.route.lines.pop_back();
        ++sim.route.line_revision;
        check(lines(draw())==lines(baked),"removed route leaves no cached segments");
        distant.points={origin+Point3{900,0,900},origin+Point3{950,0,900}};
        paths.push_back(distant);
        ++sim.landscape.revision;
        check(roads==draw().images.at(":map/roads"),
              "remote landscape publication leaves the local road bitmap intact");
        paths.pop_back();
        paths.pop_back();
        ++sim.landscape.revision;
        check(roads!=draw().images.at(":map/roads"),"published roads invalidate cached tile");
        const auto light_tile=draw().images.at(":map/roads");
        sim.options.map_theme=2;
        const auto oled=draw();
        check(oled.images.at(":map/roads")!=light_tile && std::ranges::any_of(oled.ui.items,[](const auto& item){
            return item.kind==render::Overlay::Kind::Box && item.x>880 && item.y>450 &&
                   item.w>150 && item.h>100 && item.color==render::rgb(0);
        }),
              "OLED invalidates the baked roads and uses black ground");
        sim.options.map_theme=0;
        sim.options.minimap_3d=true;
        check(filled_arrow(draw()),"perspective bus nose uses a solid white triangle");
        sim.options.minimap_buildings=true;
        auto& buildings=sim.landscape.loaded.begin()->second.buildings;
        buildings.push_back({sim.state().transform()*Mat4::translation({15,0,45}),
                             {-4,0,-4},{4,12,4}});
        const auto perspective=draw();
        check(!perspective.images.contains(":map/roads"),"perspective map always uses the live projection");
        sim.options.baked_minimap=false;
        check(std::any_of(perspective.ui.items.begin(),perspective.ui.items.end(),[](const auto& item) {
            return item.kind==render::Overlay::Kind::Triangle;
        }),"perspective minimap draws simplified building faces");
        check(std::ranges::any_of(perspective.ui.items,[&](const auto& item) {
            return item.text==sim.state().line && item.x>900 && item.y>560 && item.rotation==0;
        }),"player route plate stays upright below the map centre");
        check(std::ranges::any_of(perspective.ui.items,[](const auto& item) {
            return item.kind==render::Overlay::Kind::Triangle && item.color==render::rgb(0xc4c9ce);
        }),"projected building includes its roof");
        check(std::ranges::none_of(perspective.ui.items,[](const auto& item) {
            return item.kind==render::Overlay::Kind::Triangle && item.color==render::rgb(0x40566a);
        }),"perspective map omits civilian car markers");
        const auto walls=[](const render::Frame& frame) {
            return std::ranges::count_if(frame.ui.items,[](const auto& item) {
                return item.kind==render::Overlay::Kind::Triangle && item.color==render::rgb(0x9daab4);
            });
        };
        buildings.push_back({sim.state().transform(),{12,0,-100},{18,12,15}});
        check(walls(draw())>walls(perspective),"visible wall survives a corner behind the map camera");
        buildings.pop_back();
        const auto original_services=sim.route.services;
        const auto original_lines=sim.route.lines;
        const auto original_service=sim.route.service;
        sim.route.lines={{},{here+Point3{-15,0,0},here+Point3{15,0,0}},
                         {here+Point3{0,0,-10},here,here+Point3{0,0,10}}};
        sim.route.services.resize(2);
        sim.route.services[0].first=0;
        sim.route.services[0].last=sim.route.services[1].first=1;
        sim.route.services[1].last=2;
        ++sim.route.line_revision;
        for(bool mode:{false,true}) {
            sim.options.minimap_3d=mode;
            for(std::size_t leg=0;leg<2;++leg) {
                sim.route.service=leg;
                const auto trip=draw();
                int strokes=0;
                bool route_seen=false;
                for(const auto& item:trip.ui.items) {
                    if(item.kind==render::Overlay::Kind::Line && item.color==render::rgb(0x356cf3)) {
                        ++strokes;
                        route_seen=true;
                    }
                    if(item.kind==render::Overlay::Kind::Triangle && item.color==render::rgb(0xc4c9ce))
                        check(!route_seen,"route paints above building roofs");
                }
                check(strokes==int(leg)+1 && sim.route.active_stop(1) &&
                      !sim.route.active_stop(leg?0:2),"only active service geometry and shared terminal");
            }
        }
        sim.route.services=original_services;
        sim.route.lines=original_lines;
        sim.route.service=original_service;
        ++sim.route.line_revision;
        openbus::app::Route::Observation reading{};
        reading.forward={0,0,1};
        reading.guided.speed_limit=50.f/3.6f;
        sim.route.observe_road(.02f,sim.landscape.traffic,reading);
        const auto sign_x=[&] {
            const auto frame=draw();
            const auto found=std::ranges::find_if(frame.ui.items,[](const auto& i){
                return i.kind==render::Overlay::Kind::Box && i.color==render::rgb(0xed6159) &&
                       std::abs(i.w-36)<.1f;
            });
            check(found!=frame.ui.items.end(),"speed sign visible");
            return found->x;
        };
        check(sign_x()>890,"speed sign follows minimap");
        map_item.visible=false;
        check(sign_x()<100,"hidden map restores speed sign to instruments");
        map_item.visible=true;
        buildings.pop_back();
        sim.options.minimap_3d=sim.options.minimap_buildings=false;
        key(SDL_SCANCODE_F8);
        check(!ui.aids && draw().ui.items.empty(),"hide driving aids");
        key(SDL_SCANCODE_F9);
        check(ui.stats,"stats");
        SDL_Event chart{};
        chart.type=SDL_EVENT_KEY_DOWN;
        chart.key.down=true;
        chart.key.mod=SDL_KMOD_SHIFT;
        chart.key.scancode=SDL_SCANCODE_F9;
        input.event(chart);
        check(ui.timings.visible && !ui.frozen(),"frame history shortcut");
        ui.timings.observe(1000000);
        ui.timings.observe(18000000);
        const auto diagnostic=draw();
        check(std::any_of(diagnostic.ui.items.begin(),diagnostic.ui.items.end(),[](const auto& item) {
            return item.text.starts_with("P50  17.0") && item.text.find("Peak  17.0")!=item.text.npos;
        }),"frame interval chart");
        input.event(chart);
        check(!ui.timings.visible && ui.stats,"frame history close");
        key(SDL_SCANCODE_F9);
        chart.key.mod=SDL_KMOD_CTRL;
        input.event(chart);
        check(ui.frozen() && ui.inspector.open(),"scene inspector shortcut");
        const auto initial=draw();
        key(SDL_SCANCODE_SPACE);
        auto filtered=draw();
        check(filtered.draws.size()<initial.draws.size() && sim.options.hidden_layers[render::index(render::Layer::Terrain)],
              "geometry layer toggle");
        advance(10);
        check(sim.frame==0,"inspector holds the simulation");
        key(SDL_SCANCODE_RIGHT);
        const auto totals=draw();
        check(ui.inspector.table()==TableId::Summary &&
              std::any_of(totals.ui.items.begin(),totals.ui.items.end(),[](const auto& item){return item.text=="tick";}),
              "inspector frame totals");
        for(std::size_t n=2;n<tables.size();++n) {
            key(SDL_SCANCODE_TAB);
            auto page=draw(720,480);
            check(static_cast<std::size_t>(ui.inspector.table())==n && !page.ui.items.empty(),"inspect all categories");
            key(SDL_SCANCODE_END);
            key(SDL_SCANCODE_RIGHTBRACKET);
            draw(720,480);
        }
        click(119,130);
        check(ui.inspector.table()==TableId::Layers,"inspector pointer category");
        key(SDL_SCANCODE_R);
        check(sim.options.hidden_layers.none() && draw().draws.size()==initial.draws.size(),"restore presentation");
        key(SDL_SCANCODE_ESCAPE);
        check(!ui.frozen(),"close inspector");
        key(SDL_SCANCODE_ESCAPE);
        check(ui.menu && ui.selected<0 && draw().ui.items.size()==21,"pause form with time controls");
        click(610,177);
        check(ui.menu && !ui.setup,"gap between rows");
        ui.pointer(sim,576,570,1152,675,true);
        check(ui.menu && ui.menu_pressed==7 && !ui.quit,"quit waits for release");
        ui.menu_release(sim,575,322,1152,675);
        check(!ui.quit && ui.menu && !ui.settings.open(),"drag across rows cancels");
        const auto old_camera=scene.cameras.camera(sim,1.5f);
        click(576,510);
        advance(10);
        check(ui.camera_mode && ui.frozen() && sim.frame==0 && scene.cameras.view==View::Free &&
              draw().effects.photo.enabled,"camera mode enters frozen free flight");
        key(SDL_SCANCODE_TAB);
        key(SDL_SCANCODE_8);
        key(SDL_SCANCODE_5);
        key(SDL_SCANCODE_RETURN);
        check(scene.photo.focal==85,"camera numeric lens entry");
        scene.photo.move(-2,0);
        scene.photo.row=6;
        scene.photo.adjust(sim,1);
        check(!driver_indices(draw()) && sim.options.player_driver,"photo hides driver only for this shot");
        scene.photo.move(2,0);
        SDL_Event wheel{};
        wheel.type=SDL_EVENT_MOUSE_WHEEL;
        wheel.wheel.mouse_x=240;
        wheel.wheel.mouse_y=254;
        wheel.wheel.y=.5f;
        input.event(wheel);
        input.event(wheel);
        check(scene.photo.row==1 && scene.photo.shift_x==.1f && scene.photo.focal==85,
              "camera wheel targets hovered row and accumulates trackpad movement");
        SDL_Event press{};
        press.type=SDL_EVENT_MOUSE_BUTTON_DOWN;
        press.button.button=SDL_BUTTON_LEFT;
        press.button.x=240;
        press.button.y=218;
        input.event(press);
        SDL_Event motion{};
        motion.type=SDL_EVENT_MOUSE_MOTION;
        motion.motion.state=SDL_BUTTON_LMASK;
        motion.motion.x=265;
        motion.motion.y=254;
        input.event(motion);
        check(scene.photo.focal==90 && scene.photo.shift_x==.1f,"camera drag stays on original row");
        press.type=SDL_EVENT_MOUSE_BUTTON_UP;
        input.event(press);
        motion.motion.x=300;
        input.event(motion);
        check(scene.photo.focal==90,"release ends camera drag");
        wheel.wheel.mouse_x=500;
        input.event(wheel);
        check(scene.photo.focal>90,"wheel over scene still zooms");
        key(SDL_SCANCODE_H);
        check(draw().ui.items.empty(),"camera hides HUD");
        key(SDL_SCANCODE_H);
        key(SDL_SCANCODE_F12);
        check(scene.photo.capture && draw().ui.items.empty(),"clean camera capture");
        key(SDL_SCANCODE_ESCAPE);
        check(ui.menu && !ui.camera_mode && scene.cameras.camera(sim,1.5f)==old_camera,
              "camera restores exact driving view");
        const auto before_skip=sim.state().time;
        click(576,382);
        check(ui.menu && sim.state().time==before_skip+60 && sim.frame==0,"minute jump stays paused");
        click(576,322);
        check(ui.settings.open() && !ui.menu,"options via pause");
        key(SDL_SCANCODE_ESCAPE);
        key(SDL_SCANCODE_ESCAPE);
        click(576,260);
        check(ui.saves.open() && !ui.menu,"save via pause");
        key(SDL_SCANCODE_ESCAPE);
        key(SDL_SCANCODE_ESCAPE);
        key(SDL_SCANCODE_UP);
        check(ui.selected==7,"pause wraps to quit");
        key(SDL_SCANCODE_DOWN);
        check(ui.selected==0,"pause wraps to continue");
        click(620,148);
        check(!ui.frozen(),"continue");
        sim.time(45000);
        check(sim.state().time==45000,"clock control");
        sim.weather(.85f,0,sim.options.temperature);
        check(sim.options.cloud>.75f,"weather control");
        check(sim.bus->equipment().retarder && !sim.bus->equipment().retarder_level,"D92 retarder");
        key(SDL_SCANCODE_KP_PLUS);
        advance(3);
        check(sim.bus->equipment().retarder_level==1,"direct retarder on");
        key(SDL_SCANCODE_MINUS);
        advance(3);
        check(sim.bus->equipment().retarder_level==0,"direct retarder off");
        key(SDL_SCANCODE_BACKSLASH);advance(1);
        check(sim.bus->equipment().retarder_level==1,"direct retarder toggle");
        key(SDL_SCANCODE_BACKSLASH);advance(1);
        key(SDL_SCANCODE_1);
        key(SDL_SCANCODE_SPACE);
        key(SDL_SCANCODE_L);
        key(SDL_SCANCODE_H);
        advance(10,{.25f,0,0,0});
        key(SDL_SCANCODE_H,false);
        key(SDL_SCANCODE_Q);
        advance(125,{.65f,0,.16f,0});
        key(SDL_SCANCODE_X);
        check(sim.state().gear==vehicle::Gear::Drive && !sim.state().parking_brake,"gear and parking brake");
        check(sim.state().distance>1,"manual movement");
        advance(175,{0,.95f,0,0});
        key(SDL_SCANCODE_HOME);
        advance(8);
        check(sim.resets==1 && sim.state().parking_brake,"entry reset");
        key(SDL_SCANCODE_4);
        key(SDL_SCANCODE_5);
        key(SDL_SCANCODE_6);
        SDL_Event focus{};
        focus.type=SDL_EVENT_WINDOW_FOCUS_LOST;
        input.event(focus);
        check(ui.paused,"window focus pause");
        key(SDL_SCANCODE_P);
        key(SDL_SCANCODE_F2);
    }
    void console() {
        key(SDL_SCANCODE_GRAVE);
        check(ui.terminal.open() && !ui.frozen(),"terminal needs live script ticks");
        auto before=sim.frame;
        auto tap=[&](Button button) {key(button);advance(3);};
        tap(SDL_SCANCODE_RIGHTBRACKET);
        auto labels=draw();
        check(std::any_of(labels.ui.items.begin(),labels.ui.items.end(),[](const auto& item) {
            return item.text.starts_with("HOF   7601");
        }),"first HOF route preview");
        tap(SDL_SCANCODE_L);
        for(auto code:{SDL_SCANCODE_0,SDL_SCANCODE_7,SDL_SCANCODE_KP_6,SDL_SCANCODE_KP_0,SDL_SCANCODE_0})
            tap(code);
        tap(SDL_SCANCODE_RETURN);
        click(484,321); // Route on the terminal keypad
        advance(3);
        tap(SDL_SCANCODE_0);
        tap(SDL_SCANCODE_2);
        tap(SDL_SCANCODE_KP_ENTER);
        const auto t=sim.bus->terminal();
        check(sim.frame>before && t.ibis && t.printer && t.line==76 && t.route==2 && t.destination==107,
              "line 07600 and return route");
        check(sim.state().line=="76" && sim.state().destination=="Bauernhof" &&
              sim.bus->host().schedule && sim.bus->host().schedule->target==u"Krankenhaus",
              "signed return trip preserves assigned service");
        tap(SDL_SCANCODE_TAB);
        check(ui.terminal.fares() && draw(800,480).ui.items.size()>62,"terminal fare side at reduced size");
        tap(SDL_SCANCODE_ESCAPE);
        check(!ui.menu && !ui.terminal.open(),"close terminal");
        tap(SDL_SCANCODE_KP_DIVIDE);
        click(993,70);
        check(!ui.terminal.open(),"close terminal with pointer");
    }
    void products() {
        check(sim.desk && sim.desk->tickets().size()==10,"ten products in Hamburg pack");
        key(SDL_SCANCODE_GRAVE);
        key(SDL_SCANCODE_TAB);
        key(SDL_SCANCODE_PAGEDOWN);
        check(ui.terminal.fare_page()==1 && ui.terminal.fares(),"second fare page");
        auto f=draw(800,480);
        check(std::any_of(f.ui.items.begin(),f.ui.items.end(),[](const auto& item) {
            return item.text=="2  /  2";
        }),"page indicator");
        const auto terminal=sim.bus->terminal();
        click(765,129); // previous, between display label and connection state
        check(ui.terminal.fare_page()==0,"fare pointer page");
        key(SDL_SCANCODE_PAGEUP);
        check(ui.terminal.fare_page()==1,"backward fare wrap");
        key(SDL_SCANCODE_PAGEDOWN);
        check(!ui.terminal.fare_page() && sim.bus->terminal().fare==terminal.fare &&
              sim.bus->terminal().destination==terminal.destination,"fare browsing is independent of scripts");
        key(SDL_SCANCODE_ESCAPE);
    }
    void climate() {
        const int tick0=sim.frame;
        key(SDL_SCANCODE_Y);
        check(ui.climate.open() && !ui.frozen(),"live climate panel");
        check(draw(800,480).ui.items.size()>30,"climate readings");
        key(SDL_SCANCODE_RETURN);
        advance(5);
        check(sim.bus->climate().wiper_mode==1 && sim.frame==tick0+5,"slow wiper");
        click(791,205);
        advance(5);
        check(sim.bus->climate().wiper_mode==2,"normal wiper using mouse");
        key(SDL_SCANCODE_DOWN);
        key(SDL_SCANCODE_RETURN);
        advance(3);
        check(sim.bus->climate().washing,"washer pulse");
        advance(45);
        check(!sim.bus->climate().washing,"washer release");
        key(SDL_SCANCODE_UP);
        key(SDL_SCANCODE_LEFT);
        key(SDL_SCANCODE_SPACE);
        advance(4);
        key(SDL_SCANCODE_SPACE);
        advance(4);
        check(sim.bus->climate().wiper_mode==0,"wipers off");
        key(SDL_SCANCODE_PAGEDOWN);
        check(ui.climate.door_page() && draw().ui.items.size()>28,"doors page");
        check(sim.bus->door_count()==2,"D92 physical door count");
        key(SDL_SCANCODE_KP_ENTER);
        advance(160);
        check(sim.bus->door_opening(1)>.7f && sim.bus->door_opening(2)<.1f,"front door isolation");
        key(SDL_SCANCODE_ESCAPE);
        check(!ui.menu && !ui.climate.open(),"close climate panel");
        SDL_Event shifted{};
        shifted.type=SDL_EVENT_KEY_DOWN;
        shifted.key.down=true;
        shifted.key.mod=SDL_KMOD_SHIFT;
        shifted.key.scancode=SDL_SCANCODE_1;
        input.event(shifted);
        advance(180);
        check(sim.bus->door_opening(1)<.1f,"shifted door shortcut");
        shifted.key.scancode=SDL_SCANCODE_G;
        input.event(shifted);
        check(ui.climate.open() && ui.climate.door_page(),"direct door panel");
        click(567,65);
        check(!ui.climate.door_page(),"pointer switches panels");
        key(SDL_SCANCODE_ESCAPE);
        key(SDL_SCANCODE_KP_PERIOD);
        click(98,98);
        check(!ui.climate.open(),"close climate panel with pointer");
    }
    void timetable() {
        key(SDL_SCANCODE_BACKSPACE);
        const auto f=sim.frame;
        advance(10);
        check(ui.frozen() && sim.frame==f && ui.sheet.page()==Sheet::Timetable,"open timetable");
        check(draw().ui.items.size()>35,"timetable rows");
        key(SDL_SCANCODE_SLASH);
        advance(12);
        check(ui.sheet.page()==Sheet::Report && sim.frame==f && draw().ui.items.size()>30,"paused report");
        key(SDL_SCANCODE_TAB);
        check(ui.sheet.page()==Sheet::Timetable,"report to timetable");
        key(SDL_SCANCODE_TAB);
        check(ui.sheet.page()==Sheet::Destination && draw().ui.items.size()>27,"sign rows");
        key(SDL_SCANCODE_9);
        key(SDL_SCANCODE_2);
        key(SDL_SCANCODE_HOME);
        key(SDL_SCANCODE_DOWN);
        key(SDL_SCANCODE_RETURN);
        check(!ui.frozen() && sim.state().line=="92" && sim.state().destination=="Betriebsfahrt",
              "confirmed destination change");
        check(sim.bus->host().schedule && sim.bus->host().schedule->line==u"76","preserve active timetable");
        key(SDL_SCANCODE_DELETE);
        key(SDL_SCANCODE_5);
        key(SDL_SCANCODE_ESCAPE);
        check(sim.state().line=="92" && !ui.frozen(),"cancel sign");
        key(SDL_SCANCODE_DELETE);
        key(SDL_SCANCODE_7);
        key(SDL_SCANCODE_6);
        key(SDL_SCANCODE_HOME);
        // Depot files can use a custom ordering for the same terminus codes.
        const auto& terms=sim.bus->host().depot->termini;
        for(const auto& t:terms) {
            if(t.code==105) break;
            key(SDL_SCANCODE_DOWN);
        }
        click(853,574);
        check(sim.state().line=="76" && sim.state().destination=="Krankenhaus","mouse confirmation");
    }
    void overlay_editor() {
        const auto frame=sim.frame;
        const auto layout=sim.options.hud;
        const auto before=sim.state().parking_brake;
        const dialog::Layout form(1152,675,hud_controls::width,hud_controls::height);
        auto press=[&](dialog::Rect b) {
            click(form.left(b.x+b.w/2),form.top(b.y+b.h/2));
        };
        auto ctrl=[&](SDL_Scancode code) {
            SDL_Event e{};
            e.type=SDL_EVENT_KEY_DOWN;
            e.key.down=true;
            e.key.mod=SDL_KMOD_CTRL;
            e.key.scancode=code;
            input.event(e);
        };
        auto type=[&](const char* text) {
            SDL_Event e{};
            e.type=SDL_EVENT_TEXT_INPUT;
            e.text.text=text;
            input.event(e);
        };
        ui.settings.show(sim,SettingsTab::Interface);
        key(SDL_SCANCODE_E);
        check(ui.settings.editor() && ui.frozen(),"open HUD editor with E");
        press(hud_controls::top(2));
        press(hud_controls::prop(3));
        type("317");
        key(SDL_SCANCODE_RETURN);
        check(ui.settings.editor() && !ui.settings.entering_text(),
              "Enter commits just the chosen dimension");
        press(hud_controls::field);
        ctrl(SDL_SCANCODE_A);
        type("M\xc3\xbcnchen !");
        key(SDL_SCANCODE_LEFT);
        press(hud_controls::token(23));
        key(SDL_SCANCODE_ESCAPE);
        check(ui.settings.editor() && !ui.settings.entering_text(),"escape only leaves template input");
        ctrl(SDL_SCANCODE_D);
        ctrl(SDL_SCANCODE_Z);
        ctrl(SDL_SCANCODE_Y);
        key(SDL_SCANCODE_SPACE);
        const auto* draft=ui.settings.overlay_preview();
        check(draft && draft->hud.size()==5 && draft->hud.back().width==317 &&
              draft->hud.back().pattern=="M\xc3\xbcnchen {speed}!" && sim.options.hud==layout,
              "SDL typing, token insertion, undo, redo and duplicate");
        const auto preview=draw();
        check(std::ranges::count_if(preview.ui.items,[](const auto& item) {
            return item.text.starts_with("M\xc3\xbcnchen ") && !item.text.contains('{');
        })==2,"in-journey preview expands templates");
        advance(4);
        check(sim.frame==frame && sim.state().parking_brake==before,"preview consumes driving keys");
        key(SDL_SCANCODE_SPACE);
        key(SDL_SCANCODE_DELETE);
        key(SDL_SCANCODE_ESCAPE);
        key(SDL_SCANCODE_ESCAPE);
        check(!ui.frozen() && !ui.settings.open() && sim.options.hud==layout,
              "return from preview and cancel");
    }
    void preferences() {
        const float initial=sim.options.volume;
        const auto frame=sim.frame;
        auto open=[&] {
            SDL_Event e{};
            e.type=SDL_EVENT_KEY_DOWN;
            e.key.down=true;
            e.key.scancode=SDL_SCANCODE_F2;
            e.key.mod=SDL_KMOD_SHIFT;
            input.event(e);
        };
        open();advance(10);
        check(ui.frozen() && ui.settings.open() && sim.frame==frame && draw().ui.items.size()>40,
              "preferences pause");
        key(SDL_SCANCODE_UP);
        key(SDL_SCANCODE_RETURN);
        const auto expanded=draw();
        check(ui.settings.open() && std::ranges::any_of(expanded.ui.items,[](const auto& item){
            return item.text=="Mirror hierarchy";
        }),"Enter expands Advanced Graphics without applying");
        key(SDL_SCANCODE_RETURN);
        key(SDL_SCANCODE_DOWN);
        key(SDL_SCANCODE_RIGHT);
        key(SDL_SCANCODE_TAB);
        key(SDL_SCANCODE_TAB);
        key(SDL_SCANCODE_LEFT);
        key(SDL_SCANCODE_ESCAPE);
        check(!ui.frozen() && sim.options.volume==initial && !sim.options.max_fps,"cancel preferences");
        open();
        key(SDL_SCANCODE_RIGHT);
        for(int row=0;row<6;++row) key(SDL_SCANCODE_DOWN); // View distance
        key(SDL_SCANCODE_RIGHT);
        key(SDL_SCANCODE_TAB);
        key(SDL_SCANCODE_DOWN); // Maximum mirror resolution
        key(SDL_SCANCODE_RIGHT);
        for(int row=0;row<4;++row) key(SDL_SCANCODE_DOWN); // Mirror distance
        key(SDL_SCANCODE_RIGHT);
        key(SDL_SCANCODE_TAB); // Sound
        key(SDL_SCANCODE_LEFT);
        key(SDL_SCANCODE_TAB);
        const auto traffic=draw();
        check(std::any_of(traffic.ui.items.begin(),traffic.ui.items.end(),[](const auto& row){
            return row.text=="Scheduled buses";
        }),"AI traffic page");
        key(SDL_SCANCODE_RETURN);
        auto next=sim.options;
        ui.settings.apply_next(next);
        check(!ui.frozen() && sim.frame==frame && sim.options.max_fps==5 && sim.options.mirror_size==1024 &&
              sim.options.mirror_range==550 && sim.options.volume<initial &&
              sim.options.range==1000 && next.range==1050,
              "live and next-service preferences");
        open();key(SDL_SCANCODE_HOME);key(SDL_SCANCODE_RETURN);
        next=sim.options;
        ui.settings.apply_next(next);
        check(next.range==1000 && next.volume==initial && !next.max_fps &&
              next.traffic_interval==1 && next.mirror_interval==2 && next.mirror_fps==60 &&
              next.mirror_range==500 && next.stagger_mirrors && next.persistent_commands &&
              next.mirror_hierarchy,"restore native defaults");
    }
    void weather() {
        auto open=[&] {
            SDL_Event event{};
            event.type=SDL_EVENT_KEY_DOWN;
            event.key.down=true;
            event.key.mod=SDL_KMOD_SHIFT;
            event.key.scancode=SDL_SCANCODE_F6;
            input.event(event);
        };
        const auto initial=Atmosphere::current(sim.options).encode();
        const auto frame=sim.frame;
        open();
        advance(5);
        check(ui.atmosphere.open() && ui.frozen() && sim.frame==frame && draw().ui.items.size()>60,"weather pause");
        key(SDL_SCANCODE_DOWN);
        key(SDL_SCANCODE_RIGHT);
        key(SDL_SCANCODE_PAGEDOWN);
        key(SDL_SCANCODE_RIGHT);
        check(ui.atmosphere.preview().temperature==sim.options.temperature+1,"weather preview");
        key(SDL_SCANCODE_ESCAPE);
        check(!ui.frozen() && initial==Atmosphere::current(sim.options).encode(),"weather cancel");
        open();
        const auto date=sim.state().date;
        key(SDL_SCANCODE_DOWN);
        key(SDL_SCANCODE_RIGHT);
        click(410,111); // Sky and air
        const auto temperature=sim.options.temperature;
        click(541,177); // temperature
        key(SDL_SCANCODE_DOWN);
        key(SDL_SCANCODE_LEFT);
        key(SDL_SCANCODE_TAB);
        key(SDL_SCANCODE_DOWN);
        key(SDL_SCANCODE_LEFT);
        key(SDL_SCANCODE_RETURN);
        check(!ui.frozen() && sim.frame==frame && sim.state().date==date+std::chrono::years(1) &&
              sim.options.temperature==temperature+1 && sim.options.climate.dewpoint,"calendar and weather apply");
        sim.calendar(date,sim.state().time);
        sim.conditions(Atmosphere::decode(initial));
    }
    void start_screen() {
        auto start_options=sim.options;
        start_options.start_screen=start_options.menu=true;
        start_options.explicit_time=false;
        start_options.specified.clear();
        Setup start(sim.content,start_options);
        auto click=[&](float x,float y) {
            if(start.click(x,y,1000,768)) return start.accept();
            return std::optional<Options>{};
        };
        auto has=[&](std::string_view label) {
            render::Frame form;
            form.width=1000;form.height=768;
            start.draw(form);
            return std::any_of(form.ui.items.begin(),form.ui.items.end(),[&](const auto& i){return i.text==label;});
        };
        check(start.home() && has("Resume last journey on this map"),"initial startup form");
        check(!start.click(10,97,1366,768),"ignore letterbox");
        click(897,130);
        check(start.leave_page() && start.home(),"map dropdown closes without leaving home");
        click(135,324);
        check(has("Date and time"),"time dialog from start");
        click(449,336);
        check(start.leave_page() && !has("Date and time"),"dismiss time draft");
        if(has("Resume journey")) {
        const auto saved=click(828,717);
        check(saved && openbus::key(saved->situation.filename().string())=="laststn.osn" &&
              !saved->explicit_time && !saved->menu && !saved->start_screen,"latest state preserved");
        click(141,318);
        start.digit(0);start.digit(9);
        start.tab(1);start.digit(1);start.digit(5);
        start.tab(1);start.digit(0);start.digit(8);
        click(692,525);
        check(has("09:15:08") && !has("Date and time"),"apply date and time");
        const auto changed=click(828,717);
        check(changed && changed->explicit_time && changed->time==33308 && changed->date==saved->date,
              "time draft reaches imported situation");
        click(110,366);
        const auto restored=click(828,717);
        check(restored && !restored->explicit_time && restored->time==saved->time,"use saved time again");
        } else {
            click(130,463);
            check(has("Choose service"),"disabled resume cannot launch a substitute");
        }
        click(207,721);
        check(start.requested()==StartScreen::Action::Settings,"open preferences");
        click(205,189);
        check(start.requested()==StartScreen::Action::Drivers,"open personnel file");
        click(367,189);
        check(start.requested()==StartScreen::Action::NewDriver,"open new driver form");
        click(357,728);
        check(!start.home() && start.leave_page() && start.home(),"tutorial picker and back");
        click(134,502);click(828,717);
        check(!start.home() && start.leave_page() && start.home(),"vehicle picker and back");
        click(157,542);
        check(!has("No saved situations for this map"),"empty situations stay hidden");
        if(!sim.content.find("Situations/Linie 5.osn").empty()) {
            auto berlin_options=start_options;
            berlin_options.map="Berlin-Spandau";
            Setup berlin(sim.content,berlin_options);
            check(!berlin.click(157,542,1000,768),"select saved services");
            render::Frame form;
            form.width=1000;form.height=768;
            berlin.draw(form);
            check(std::any_of(form.ui.items.begin(),form.ui.items.end(),[](const auto& item){
                return item.text=="Line 5";
            }),"Berlin situation names");
        }
        click(84,720);
        check(start.requested()==StartScreen::Action::Quit && start.requested()==StartScreen::Action::None,
              "close request consumed once");
        key(SDL_SCANCODE_ESCAPE);
        Rig::click(576,206);
        check(ui.new_game && ui.setup && !ui.menu,"pause to start form");
        ui.new_game=ui.setup=false;
    }
    void choice() {
        start_screen();
        key(SDL_SCANCODE_F10);
        check(ui.setup && ui.frozen(),"start chooser");
        Setup picker(sim.content,sim.options);
        auto choice=picker.accept();
        check(choice && choice->selection.trip==0 && choice->spawn==0 && choice->cold,"current trip defaults to cold start");
        picker.move(-5);  // Number of linked trips
        picker.change(1);
        picker.move(5);
        auto multiple=picker.accept();
        check(multiple && multiple->trip_count==2,"through service selection");
        picker.move(-5);
        picker.change(-1);
        picker.move(1);  // First trip row
        picker.change(1);
        picker.move(4);
        auto next=picker.accept();
        check(next && next->selection.trip==1 && next->spawn==3 &&
              next->time!=choice->time && !next->menu && next->save.empty(),"trip change");
        render::Frame menu;
        menu.width=1152;menu.height=675;
        picker.draw(menu);
        check(picker.click(570,544,1152,675),"start button");
        check(!picker.click(0,10,1152,675),"chooser margin");
        check(!menu.ui.items.empty(),"chooser draw");
        Session candidate(*next);
        Presentation pending(candidate);
        check(!pending.build(480,270).draws.empty() &&
              candidate.state().destination!=sim.state().destination && !candidate.state().engine_on,"cold replacement ride");
        check(sim.landscape.start==0,"preview did not alter current service");
        auto ready_options=sim.options;
        ready_options.auto_start_bus=true;
        Setup ready_picker(sim.content,ready_options);
        auto ready_choice=ready_picker.accept();
        check(ready_choice && !ready_choice->cold,"auto-start preference prepares new journey");
        Journey ready(*ready_choice);
        check(ready.sim.state().engine_on &&
              ready.sim.bus->machine().locals.at("cp_fahrerlicht_sw")>0,
              "ready bus starts with driver light");
        Setup conditions(sim.content,sim.options);
        conditions.page(1);
        conditions.change(-1); // 1991
        conditions.move(1);conditions.change(-2); // April
        conditions.move(1);conditions.change(1);
        conditions.move(1);conditions.change(1); // Chrono
        conditions.move(1);conditions.change(1); // first local preset
        conditions.move(3);conditions.change(1); // collision
        conditions.move(1);conditions.change(1); // advanced sales
        conditions.move(1);conditions.change(-2); // Busy to Light
        conditions.move(1);conditions.change(1); // manual gearbox
        conditions.move(1);
        check(!conditions.accept(),"conditions should return to service chooser");
        auto applied=conditions.accept();
        check(applied && date_string(applied->date)=="1991-04-02" &&
              applied->selection.service_date==applied->date && applied->ticket_mode==2 &&
              applied->manual && applied->collisions && applied->cars==8 && applied->walkers==12 && applied->buses==4,
              "conditions should reach replacement journey");
        if(!weather_files(sim.content).empty()) check(!applied->weather_file.empty(),"weather preset");
        if(!sim.content.find("Situations/Linie 5.osn").empty()) {
            Setup scenarios(sim.content,sim.options);
            scenarios.page(-2);
            render::Frame page;
            page.width=1152;page.height=675;
            scenarios.draw(page);
            check(page.ui.items.size()>22,"situation choices");
            auto imported=scenarios.accept();
            check(imported && !imported->situation.empty() && imported->selection.service_date==imported->date &&
                  !imported->menu && !imported->autodrive,"situation selection");
            scenarios.move(1);
            auto second=scenarios.accept();
            check(second && second->situation!=imported->situation,"situation scrolling");
        }
        ui.setup=false;
    }
    void sales() {
        key(SDL_SCANCODE_O);
        for(int i=0;i<9000 && !sim.desk->stats().sold;++i) advance(1);
        check(sim.desk->automatic() && !ui.manual_sale(sim) && sim.desk->stats().sold,"AUTO serves customers");
        key(SDL_SCANCODE_O);
        advance(1);
        check(!sim.desk->automatic(),"manual takeover restores sales");
    }
};

void verify_workshop(Options options,SDL_Window* window,const fs::path& path) {
    options.fuel=.25f;
    options.time=23*3600;
    options.workshop=3193;
    check(!inspect_or_prepare(options),"open a service site");
    Tester test(options,window);
    auto& sim=test.sim;
    auto open=[&] {
        SDL_Event event{};
        event.type=SDL_EVENT_KEY_DOWN;
        event.key.down=true;
        event.key.mod=SDL_KMOD_SHIFT;
        event.key.scancode=SDL_SCANCODE_I;
        test.input.event(event);
    };
    auto state=[&] {return sim.bus->maintenance();};
    auto enter=[&] {test.key(SDL_SCANCODE_RETURN);};
    open();
    test.advance(10);
    check(test.ui.maintenance.open() && test.ui.frozen() && sim.frame==0 &&
          test.draw().ui.items.size()>32 && state().on_depot && state().fraction==.25f,"workshop start");
    enter();
    test.advance(50);
    check(!test.ui.frozen() && state().refuelling && state().fraction>.25f,"pump starts");
    open();
    enter();
    check(!state().refuelling && !test.ui.frozen(),"pump stops");
    open();
    test.key(SDL_SCANCODE_UP);
    enter();
    check(!state().washing && test.ui.frozen(),"clean bus");
    test.key(SDL_SCANCODE_TAB);
    enter();
    check(!state().engine_fault,"test needs confirmation");
    test.key(SDL_SCANCODE_ESCAPE);
    check(test.ui.maintenance.open() && !state().engine_fault,"cancel test");
    enter();enter();
    check(state().engine_fault && state().repair_minutes==75 && state().callout_minutes==0,"engine test");
    const auto date=sim.state().date;
    const auto time=sim.state().time;
    test.key(SDL_SCANCODE_TAB);
    test.key(SDL_SCANCODE_DOWN);
    enter();
    check(state().engine_fault && time==sim.state().time,"pending repair");
    enter();
    check(!state().engine_fault && std::abs(sim.state().time-(time+4500-86400))<.01f &&
          std::chrono::sys_days{sim.state().date}==std::chrono::sys_days{date}+std::chrono::days(1),
          "repair time crosses midnight");
    test.key(SDL_SCANCODE_ESCAPE);
    test.advance(20);
    test.run.save(path);
    Options again;
    again.root=options.root;
    again.resume=path;
    prepare_resume(again);
    Journey replay(again);
    check(replay.sim.frame==sim.frame && replay.sim.state().date==sim.state().date &&
          replay.sim.bus->maintenance().fraction==state().fraction,"workshop replay");
    std::cout<<"Maintenance, pump, fault and next-day repair replay passed\n";
}

void verify_lessons(Options options,SDL_Window* window,const fs::path& path) {
    Content content(options.root);
    if(tutorial::available(content).empty()) return;
    Setup menu(content,options);
    menu.page(-1);
    auto course=menu.accept();
    check(course && course->tutorial && course->course && course->reading_lesson && course->pose,
          "course selection from F10");
    const auto lang=course->language;
    menu.change(1);
    auto second=menu.accept();
    check(second && (tutorial::languages(content,course->tutorial).size()<2 || second->language!=lang),"language selection");
    if(course->tutorial!=1) return;
    course->lesson=2300;
    Tester test(*course,window);
    auto& ui=test.ui;
    auto& o=test.sim.options;
    check(ui.lesson.open() && ui.frozen(),"lesson should stop simulation");
    test.advance(6);
    check(test.sim.frame==0 && test.draw().ui.items.size()>15,"lesson text");
    test.key(SDL_SCANCODE_TAB);
    check(test.draw().ui.items.size()<10,"illustration");
    test.click(420,380);
    check(test.draw().ui.items.size()>15,"close enlarged illustration");
    test.key(SDL_SCANCODE_SPACE);
    test.advance(6);
    check(!ui.frozen() && !o.reading_lesson && test.sim.frame==6,"practice resumes");
    test.key(SDL_SCANCODE_F5);
    check(test.scene.cameras.view==View::Map,"practice map");
    SDL_Event shift{};
    shift.type=SDL_EVENT_KEY_DOWN;
    shift.key.scancode=SDL_SCANCODE_F1;
    shift.key.down=true;
    shift.key.mod=SDL_KMOD_SHIFT;
    test.input.event(shift);
    const auto frame=test.draw();
    check(ui.lesson.open() && std::any_of(frame.ui.items.begin(),frame.ui.items.end(),[](const auto& item){
        return item.text=="CONTROL USED";
    }),"return to lesson and observe input");
    test.key(SDL_SCANCODE_PAGEDOWN);
    check(o.lesson==2400,"next lesson by page ID");
    test.key(SDL_SCANCODE_HOME);
    check(o.lesson==o.course->pages.front().id,"intro page");
    test.key(SDL_SCANCODE_DOWN);
    test.key(SDL_SCANCODE_UP);
    test.key(SDL_SCANCODE_END);
    check(o.lesson==o.course->pages.back().id,"last page");
    test.click(193,590);
    check(o.lesson==o.course->pages[o.course->pages.size()-2].id,"previous lesson by pointer");
    test.click(367,590);
    check(!ui.frozen(),"practise button");
    test.click(590,45);
    check(ui.frozen(),"lesson badge");
    test.run.save(path);
    Options open;
    open.root=options.root;
    open.resume=path;
    prepare_resume(open);
    check(open.course && open.tutorial==o.tutorial && open.language==o.language && open.lesson==o.lesson &&
          open.reading_lesson,"lesson bookmark");
    Journey resumed(open);
    check(resumed.sim.frame==6,"lesson replay");
    std::cout<<"Lesson selection, navigation, vehicle practice, feedback and bookmark passed\n";
}

void verify_saves(Options o,SDL_Window* window) {
    auto location=platform::temporary_directory(fs::temp_directory_path(),"omsi-slot-test-");
    const auto backup=platform::environment_path("XDG_STATE_HOME");
    struct Cleanup {
        fs::path where;
        fs::path restore;
        ~Cleanup() {
            platform::set_environment("XDG_STATE_HOME",restore);
            std::error_code ec;
            fs::remove_all(where,ec);
        }
    } cleanup{location,backup};
    platform::set_environment("XDG_STATE_HOME",location);
    Tester test(o,window);
    const auto photos=photo_folder(test.sim.content);
    const auto png=photos/"first.png";
    verify_output(test.sim.content,png);
    render::write_png(png,Image{1,1,{255,255,255,255}});
    check(fs::file_size(png)>0 && photo_folder(test.sim.content)==photos,
          "first photo creates a reusable output folder");
    auto& panel=test.ui.saves;
    auto shortcut=[&](SDL_Scancode key) {
        SDL_Event e{};
        e.type=SDL_EVENT_KEY_DOWN;e.key.down=true;
        e.key.mod=SDL_KMOD_SHIFT;e.key.scancode=key;
        test.input.event(e);
    };
    test.advance(10);
    shortcut(SDL_SCANCODE_F7);
    test.advance(10);
    check(test.sim.frame==10 && panel.open() && panel.saving(),"save panel freezes");
    test.key(SDL_SCANCODE_N);
    check(panel.typing(),"save name input");
    SDL_Event type{};
    type.type=SDL_EVENT_TEXT_INPUT;
    type.text.text="Spätdienst Ä";
    test.input.event(type);
    test.key(SDL_SCANCODE_BACKSPACE);
    type.text.text="1";
    test.input.event(type);
    test.key(SDL_SCANCODE_RETURN);
    check(panel.pending() && !panel.typing(),"submit slot name");
    auto restored=panel.apply(test.run,View::Cab);
    const auto slot=slot_path(test.sim.content,"Spätdienst 1",false);
    check(!panel.open() && !restored && preview_journey(slot).ticks==10,"saved journey preview");
    test.advance(12);
    shortcut(SDL_SCANCODE_F7);
    test.click(201,232);
    test.key(SDL_SCANCODE_RETURN);
    check(panel.confirming() && !panel.pending(),"existing slot needs confirmation");
    test.key(SDL_SCANCODE_ESCAPE);
    check(!panel.confirming() && panel.open(),"cancel overwrite");
    test.key(SDL_SCANCODE_RETURN);
    test.key(SDL_SCANCODE_RETURN);
    test.run.save(slot);
    fs::last_write_time(slot,fs::last_write_time(slot)+std::chrono::seconds(3));
    panel.apply(test.run,View::Exterior);
    check(panel.open() && !panel.pending(),"changed destination");
    test.key(SDL_SCANCODE_ESCAPE);
    shortcut(SDL_SCANCODE_F12);
    check(!panel.saving() && panel.open(),"switch to load");
    test.key(SDL_SCANCODE_RETURN);
    check(panel.confirming() && !panel.pending(),"confirm resume");
    test.key(SDL_SCANCODE_RETURN);
    restored=panel.apply(test.run,View::Cab);
    check(restored && restored->checkpoint && restored->view==View::Cab && restored->save.empty(),"resume candidate");
    Journey loaded(*restored);
    check(loaded.sim.frame==22,"slot replay tick");
    test.key(SDL_SCANCODE_ESCAPE);
    std::cout<<"Named save, Unicode entry, pointer, stale file, cancellation and slot replay passed\n";

    auto& cards=test.ui.drivers;
    shortcut(SDL_SCANCODE_F4);
    test.advance(20);
    check(cards.open() && test.sim.frame==22,"driver selection freezes");
    test.key(SDL_SCANCODE_N);
    check(cards.typing() && SDL_TextInputActive(window),"start name entry");
    type.text.text="Spätdienst Ü";
    test.input.event(type);
    test.key(SDL_SCANCODE_BACKSPACE);
    type.text.text="2";
    test.input.event(type);
    test.key(SDL_SCANCODE_TAB);
    test.key(SDL_SCANCODE_RIGHT);
    check(!cards.typing() && !SDL_TextInputActive(window),"marker input");
    test.key(SDL_SCANCODE_RETURN);
    check(cards.open() && !cards.editing() && !test.sim.options.card,"create without activation");
    const auto record=DriverCard::find(test.sim.content,"Spätdienst 2");
    test.key(SDL_SCANCODE_A);
    test.key(SDL_SCANCODE_RETURN);
    check(DriverCard::find(test.sim.content,record.id).archived,"archive with confirmation");
    test.key(SDL_SCANCODE_A);
    test.key(SDL_SCANCODE_RETURN);
    check(!DriverCard::find(test.sim.content,record.id).archived,"restore with confirmation");
    check(record.marker=="M" && record.birthday==date_string(std::chrono::year_month_day{std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now())}) && record.revision==1,"driver fields");
    test.key(SDL_SCANCODE_RETURN);
    check(cards.open() && !test.sim.options.card,"explicit driver confirmation");
    test.key(SDL_SCANCODE_ESCAPE);
    check(cards.open() && !test.sim.options.card,"cancel driver confirmation");
    test.key(SDL_SCANCODE_RETURN);
    test.key(SDL_SCANCODE_RETURN);
    check(!cards.open() && test.sim.options.card && test.sim.options.driver==record.identity() &&
          test.sim.report.saved_profile()==record.identity() && !test.sim.report.drive.id.empty(),"claim current drive");
    const auto id=test.sim.report.drive.id;
    test.sim.report.commit(test.sim);
    const auto book=record.logbook(test.sim.content);
    check(!fs::exists(book),"unserved practice omitted");
    shortcut(SDL_SCANCODE_F4);
    test.key(SDL_SCANCODE_A);
    check(!DriverCard::find(test.sim.content,record.id).archived,"active driver archive protection");
    test.key(SDL_SCANCODE_TAB);
    const auto log=test.draw();
    check(std::any_of(log.ui.items.begin(),log.ui.items.end(),[](const auto& item) {
        return item.text=="RECORDED DUTIES";
    }),"driver history tab");
    test.key(SDL_SCANCODE_E);
    type.text.text="Another shift";
    test.input.event(type);
    test.key(SDL_SCANCODE_RETURN);
    check(test.sim.report.display_name=="Another shift" && test.sim.report.drive.id==id &&
          test.sim.options.logbook==book,"active driver rename");
    test.key(SDL_SCANCODE_N);
    type.text.text="Test colleague";
    test.input.event(type);
    test.key(SDL_SCANCODE_RETURN);
    test.key(SDL_SCANCODE_RETURN);
    test.key(SDL_SCANCODE_RETURN);
    auto next=test.sim.options;
    cards.apply_next(next);
    check(!cards.open() && cards.staged() && next.card && next.card->name=="Test colleague" &&
          next.driver!=test.sim.options.driver && next.logbook!=book && !fs::exists(next.logbook),
          "another identity is staged for next service");
    test.advance(8);
    test.sim.report.commit(test.sim);
    check(!fs::exists(book) && !fs::exists(next.logbook),"original book stays current");
    std::cout<<"Driver browser, creation date, Unicode name, confirmation, history and next duty passed\n";
}

void verify_duty(Options o,SDL_Window* window) {
    o.schedule="none";
    o.time=4*3600+8*60+10;
    Tester test(o,window);
    auto& panel=test.ui.duties;
    auto& cameras=test.scene.cameras;
    const auto original=test.draw();
    const auto open=[&] {
        SDL_Event e{};
        e.type=SDL_EVENT_KEY_DOWN;e.key.down=true;
        e.key.mod=SDL_KMOD_SHIFT;e.key.scancode=SDL_SCANCODE_F5;
        test.input.event(e);
    };
    open();
    test.advance(30);
    check(test.sim.frame==0 && panel.open() && panel.nearby() && panel.selected(),"live service search freezes");
    const auto id=panel.selected()->id;
    const auto target=panel.selected()->transform.point({0,1.5f,.6f});
    test.key(SDL_SCANCODE_V);
    const auto watch=test.draw();
    const auto* bus=cameras.followed(test.sim);
    check(bus && bus->id==id && !panel.open() && cameras.view==View::Exterior,"camera watching local service");
    check(length(watch.camera.position-target)<18 &&
          length(watch.camera.position-original.camera.position)>10,"camera is near selected bus");
    test.advance(10);
    check(test.sim.frame==10 && cameras.followed(test.sim),"camera did not release after tick");
    test.key(SDL_SCANCODE_F3);
    check(!cameras.followed(test.sim),"camera back to player");
    open();
    test.key(SDL_SCANCODE_RETURN);
    check(panel.confirming() && !panel.pending(),"new service confirmation");
    test.key(SDL_SCANCODE_ESCAPE);
    check(panel.open() && !panel.confirming(),"cancel switch");
    const auto fleet=test.scene.fleet_assignment(panel.selected()->id);
    check(fleet && !fleet->number.empty(),"assigned fleet identity");
    test.key(SDL_SCANCODE_B);
    test.key(SDL_SCANCODE_RETURN);
    test.key(SDL_SCANCODE_RETURN);
    check(panel.pending(),"accept active bus");
    auto moving=panel.apply(test.sim,test.scene);
    check(moving && moving->duty && moving->duty->speed>0 && !moving->autodrive && !moving->checkpoint &&
          moving->save.empty() && moving->drive.empty() && moving->sheet==Sheet::None && moving->view==View::Cab,
          "new live duty options");
    check(test.sim.content.require(moving->bus)==fleet->bus && moving->number==fleet->number &&
          moving->plate==fleet->registration && moving->livery==fleet->paint,"keep visible bus details");
    Journey joined(*moving);
    check(joined.sim.state().gear==vehicle::Gear::Drive &&
          std::abs(joined.sim.state().speed-moving->duty->speed)<.02f &&
          joined.sim.route.index==moving->stop && joined.sim.scheduled.buses().empty(),"handoff speed, lane and reservation");
    // The pending ride and the original can coexist. A failed load may
    // return to the paused browser without mutating the original.
    test.key(SDL_SCANCODE_TAB);
    check(!panel.nearby() && panel.selected(),"timetable mode");
    test.key(SDL_SCANCODE_RIGHT);
    check(panel.relief() && *panel.relief()==panel.selected()->stop,"next actual platform");
    test.key(SDL_SCANCODE_END);
    check(panel.relief() && *panel.relief()==panel.selected()->platforms.size()-1,"final row");
    test.key(SDL_SCANCODE_HOME);
    check(!panel.relief(),"join now");
    test.click(1008,370);
    check(panel.relief().has_value(),"click next stop");
    test.key(SDL_SCANCODE_O);
    test.key(SDL_SCANCODE_L);
    test.key(SDL_SCANCODE_RETURN);
    test.key(SDL_SCANCODE_RETURN);
    auto relief=panel.apply(test.sim,test.scene);
    check(relief && relief->duty && relief->duty->speed==0 && relief->autodrive && relief->estimate_load && relief->time>o.time,
          "future passenger call");
    test.key(SDL_SCANCODE_T);
    check(panel.selected() && panel.selected()->time>o.time,"find next eligible departure");
    test.key(SDL_SCANCODE_F5);
    check(panel.selected() && panel.selected()->time==test.sim.state().time,"refresh current time");
    test.key(SDL_SCANCODE_ESCAPE);
    check(!test.ui.frozen() && !test.sim.options.duty && test.sim.frame==10,"original service unaffected");
    std::cout<<"Scheduled search, live tracking, moving transfer, timetable and relief selection passed\n";
}

void verify_couplings(Options o,SDL_Window* window) {
    o.bus="Vehicles/VanHool_A3xx/VHA32598_Main.bus";
    if(!fs::is_regular_file(o.root/o.bus)) return;
    Tester test(o,window);
    check(test.sim.bus->trailers().size()==2,"expected two joints");
    SDL_Event e{};
    e.type=SDL_EVENT_KEY_DOWN;
    e.key.down=true;
    e.key.scancode=SDL_SCANCODE_F3;
    e.key.mod=SDL_KMOD_SHIFT;
    for(auto index:{1u,2u,0u}) {
        test.input.event(e);
        check(test.ui.coupling==index && !test.ui.frozen(),"coupling selection");
        test.advance(2);
        const auto frame=test.draw();
        const auto gauge=std::find_if(frame.ui.items.begin(),frame.ui.items.end(),[](const auto& item) {
            return item.text=="Body forward";
        });
        check((gauge!=frame.ui.items.end())==(index!=0),"coupling gauge presence");
    }
    check(test.sim.frame==6,"coupling freezes simulation");
    std::cout<<"Both articulated joints, gauge selection and live simulation passed\n";
}

void verify_commands(Options o,SDL_Window* window) {
    using A=MenuAction;
    Rig test(o,window);
    auto& menu=test.ui.commands;
    auto tap=[&]{
        test.key(SDL_SCANCODE_LALT);
        test.key(SDL_SCANCODE_LALT,false);
    };
    auto type=[&](const char* text) {
        SDL_Event e{};
        e.type=SDL_EVENT_TEXT_INPUT;
        e.text.text=text;
        test.input.event(e);
    };
    auto button=[&](SDL_GamepadButton value){
        SDL_Event e{};
        e.type=SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        e.gbutton.button=static_cast<Uint8>(value);
        test.input.event(e);
    };
    test.sim.options.route_markers=false;
    tap();
    test.advance(10);
    check(menu.open() && test.sim.frame==0 && SDL_TextInputActive(window),"actions pause and text input");
    check(menu.grid() && menu.size()==15 && menu.selected()==A::NewService,"five by three command grid");
    test.key(SDL_SCANCODE_DOWN);
    test.key(SDL_SCANCODE_DOWN);
    check(menu.selected()==A::RouteMarkers,"quick Aids button selects route markers");
    test.key(SDL_SCANCODE_RETURN);
    check(!menu.open() && test.sim.options.route_markers && test.ui.aids,"route markers enable independently of F8");
    test.key(SDL_SCANCODE_F8);
    test.key(SDL_SCANCODE_F8);
    check(test.sim.options.route_markers && test.ui.aids,"F8 leaves route markers enabled");
    tap();
    test.key(SDL_SCANCODE_HOME);
    test.key(SDL_SCANCODE_DOWN);
    test.key(SDL_SCANCODE_DOWN);
    test.key(SDL_SCANCODE_RETURN);
    check(!menu.open() && !test.sim.options.route_markers,"quick Aids button hides route markers");
    tap();
    test.key(SDL_SCANCODE_HOME);
    const auto view=test.draw(480,270);
    check(view.ui.items.size()>=17,"all buttons and arrow visible in minimum window");
    test.key(SDL_SCANCODE_LEFT);
    check(menu.selected()==A::Autodrive,"wrap on the same row");
    test.key(SDL_SCANCODE_DOWN);
    check(menu.selected()==A::Workshop,"keep column when moving vertically");
    test.key(SDL_SCANCODE_END);
    check(menu.selected()==A::Report,"last quick action");
    test.click(900,436);
    check(!menu.open() && test.ui.remove_bus && !test.ui.quit,"remove current bus requests return to start");
    test.ui.remove_bus=false;
    tap();
    test.key(SDL_SCANCODE_TAB);
    check(!menu.grid() && menu.selected()==A::NewService,"Tab expands to command list");
    for(int i=0;i<6;++i) {
        check(menu.size()>=5 && !test.draw(640,360).ui.items.empty(),"action categories and small window");
        test.key(SDL_SCANCODE_END);
        test.key(SDL_SCANCODE_DOWN);
        check(menu.selection()==0,"action wrap");
        test.key(SDL_SCANCODE_TAB);
    }
    type("für 😀");
    test.key(SDL_SCANCODE_BACKSPACE);
    check(menu.query()=="für " && !menu.size(),"codepoint erase and no matches");
    test.key(SDL_SCANCODE_RETURN);
    check(menu.open(),"empty search refuses activation");
    test.key(SDL_SCANCODE_ESCAPE);
    type("cOuPLing");
    check(menu.selected()==A::Coupling,"coupling shortcut name");
    test.key(SDL_SCANCODE_ESCAPE);
    type("aRTicUlated");
    check(menu.selected()==A::Coupling,"case-insensitive lookup");
    test.key(SDL_SCANCODE_RETURN);
    check(menu.open() && !test.ui.coupling,"missing joint blocked");
    test.key(SDL_SCANCODE_ESCAPE);
    type("find a bus");
    test.key(SDL_SCANCODE_RETURN);
    check(!menu.open() && test.ui.duties.open() && !SDL_TextInputActive(window),"actions open duty panel");
    test.key(SDL_SCANCODE_ESCAPE);
    test.key(SDL_SCANCODE_ESCAPE);
    check(test.ui.menu,"pause menu before actions");
    button(SDL_GAMEPAD_BUTTON_NORTH);
    check(menu.open() && !test.ui.menu,"controller opens actions");
    button(SDL_GAMEPAD_BUTTON_EAST);
    check(!menu.open() && test.ui.menu,"action close restores pause menu");
    test.click(727,45);
    check(test.ui.menu && !menu.open(),"outside pause form");
    tap();
    check(menu.open(),"Alt from pause menu");
    test.key(SDL_SCANCODE_TAB);
    test.click(625,225); // camera tab of the second-level list
    check(menu.selected()==A::Cab,"pointer tab");
    test.click(355,268); // driver seat
    check(test.scene.cameras.view==View::Cab && !test.ui.frozen(),"pointer action");
    test.click(576,667);
    check(!menu.open(),"no invisible command target over the cab");
    tap();
    check(menu.grid(),"Alt reopens actions");
    test.click(1127,649);
    check(!menu.open() && menu.arrow(1127,649,1152,675),"collapse quick menu");
    test.click(1127,649);
    check(menu.grid(),"reopen quick menu");
    button(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    check(!menu.grid() && menu.selected()==A::Cab,"controller reaches remembered category");
    button(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    button(SDL_GAMEPAD_BUTTON_SOUTH);
    check(!menu.open() && test.scene.cameras.view==View::Passenger,"controller activation");
    tap();
    type("map text");
    test.key(SDL_SCANCODE_RETURN);
    check(menu.labels() && menu.object() && menu.size()>0,"map labels");
    std::size_t objects=0;
    for(const auto& entry:map_text(test.sim)) {
        check(!entry.text.empty() && !entry.matches.empty(),"map label has an object");
        objects+=entry.matches.size();
    }
    check(objects>=menu.size(),"object count");
    test.key(SDL_SCANCODE_END);
    check(menu.selection()==menu.size()-1,"text list last entry");
    test.key(SDL_SCANCODE_HOME);
    const auto pos=menu.object()->position;
    test.key(SDL_SCANCODE_RIGHT);
    test.key(SDL_SCANCODE_LEFT);
    check(menu.occurrence()==0 && length(menu.object()->position-pos)<.01f,"label occurrences wrap");
    test.key(SDL_SCANCODE_RETURN);
    check(test.ui.paused && test.scene.cameras.view==View::Free &&
          length(test.scene.cameras.free_position-pos)<10 && !SDL_TextInputActive(window),"paused label inspection");
    test.key(SDL_SCANCODE_P);
    tap();
    type("entry points");
    test.key(SDL_SCANCODE_RETURN);
    check(menu.places() && menu.size()==test.sim.landscape.map.spawns.size(),"all entry points");
    test.key(SDL_SCANCODE_RETURN);
    check(menu.confirming() && test.sim.resets==0,"reset confirmation");
    test.key(SDL_SCANCODE_DOWN);
    check(!menu.confirming(),"navigation disarms reset");
    const auto target=menu.index();
    test.key(SDL_SCANCODE_RETURN);
    test.key(SDL_SCANCODE_RETURN);
    check(!menu.open() && test.sim.resets==1 && test.sim.landscape.start==target,"confirmed entry point");
    tap();
    SDL_Event focus{};
    focus.type=SDL_EVENT_WINDOW_FOCUS_LOST;
    test.input.event(focus);
    check(!menu.open() && !SDL_TextInputActive(window) && test.ui.paused,"focus loss releases text input");
    test.key(SDL_SCANCODE_P);
    test.key(SDL_SCANCODE_LALT);
    test.key(SDL_SCANCODE_F9);
    test.key(SDL_SCANCODE_LALT,false);
    check(!menu.open(),"Alt chord must not open tray");
    tap();
    type("mouse driving");
    test.key(SDL_SCANCODE_RETURN);
    check(test.ui.mouse.enabled() && !test.ui.mouse.engaged(),"mouse mode starts neutral");
    const auto mouse_ui=test.draw();
    check(std::none_of(mouse_ui.ui.items.begin(),mouse_ui.ui.items.end(),[](const auto& item) {
        return item.text.starts_with("Mouse ready") || item.text.starts_with("Mouse driving");
    }),"mouse steering adds no screen indicator");
    test.click(1151,0);
    vehicle::Controls request{};
    for(int n=0;n<50;++n) request=test.input.controls(tick);
    check(test.ui.mouse.engaged() && request.steer>.99f && request.throttle==1 && request.brake==0,
          "mouse drive axes through SDL");
    SDL_Event mouse{};
    mouse.type=SDL_EVENT_MOUSE_MOTION;
    mouse.motion.x=576;
    mouse.motion.y=675;
    test.input.event(mouse);
    request=test.input.controls(tick);
    check(request.steer==0 && request.throttle==0 && request.brake==1,"mouse braking");
    test.key(SDL_SCANCODE_P);
    test.key(SDL_SCANCODE_P);
    check(test.ui.mouse.enabled() && !test.ui.mouse.engaged(),"pause cancels latched pointer");
    test.click(576,337);
    test.input.event(focus);
    check(!test.ui.mouse.enabled() && test.ui.paused,"mouse driving disarms on focus loss");
    test.key(SDL_SCANCODE_P);
    mouse={};
    mouse.type=SDL_EVENT_KEY_DOWN;
    mouse.key.down=true;
    mouse.key.mod=SDL_KMOD_SHIFT;
    mouse.key.scancode=SDL_SCANCODE_O;
    test.input.event(mouse);
    check(test.ui.mouse.enabled() && !test.ui.autodrive,"mouse shortcut");
    mouse={};
    mouse.type=SDL_EVENT_MOUSE_BUTTON_DOWN;
    mouse.button.button=SDL_BUTTON_RIGHT;
    test.input.event(mouse);
    check(!test.ui.mouse.enabled(),"right click restores cab input");
    test.ui.autodrive=true;
    test.input.event(focus);
    check(!test.ui.frozen(),"automatic driving continues on focus loss");
    test.ui.autodrive=false;
    std::cout<<"Mouse steering and pedals, initial blend, focus and manual takeover passed\n";
    std::cout<<"Action categories, search, pointer, pad, map labels and confirmed placement passed\n";
}

void verify_desktop(Options options,SDL_Window* window,const fs::path& path) {
    Tester test(options,window);
    test.verify_input();
    test.climate();
    test.console();
    test.timetable();
    test.overlay_editor();
    test.preferences();
    test.weather();
    test.choice();
    test.sales();
    test.run.save(path);
    Options open;
    open.root=options.root;
    open.resume=path;
    prepare_resume(open);
    Journey replay(open);
    check(replay.sim.frame==test.sim.frame && replay.automatic==test.run.automatic,"resume");
    for(int i=0;i<250;++i) {
        replay.step(replay.automatic);
        test.advance(1);
    }
    auto a=path.string()+"-a",b=path.string()+"-b";
    replay.save(a);
    test.run.save(b);
    check(read_text(a)==read_text(b),"resumed manual history differs from reference");
    std::cout<<"Input, pause, views, service switch, cab, fare desk and manual journey replay passed\n";
}

void verify_rail_presentation(Options options, SDL_Window* window) {
    if(Content(options.root).find("maps/Berlin-Spandau/global.cfg").empty()) return;
    options.map="Berlin-Spandau";
    options.spawn=41;
    options.cars=options.walkers=options.buses=0;
    options.range=500;
    options.schedule="none";
    Rig test(options,window);
    auto& scene=test.scene;
    unsigned seen=0;
    const auto rail=[](const render::Draw& d){return d.source.layer==render::Layer::Rail;};
    for(int tick=0;tick<=2250;tick+=15) {
        if(tick) test.advance(15);
        const auto& held=scene.build_reused(1152,675);
        const auto fresh=scene.build(1152,675);
        const auto count=std::ranges::count_if(held.draws,rail);
        check(count==std::ranges::count_if(fresh.draws,rail),"rail visibility differs");
        if(!count) continue;
        ++seen;
        auto other=fresh.draws.begin();
        for(const auto& d:held.draws) {
            if(!rail(d)) continue;
            other=std::find_if(other,fresh.draws.end(),rail);
            check(other!=fresh.draws.end() && d.mesh==other->mesh && d.source.id==other->source.id &&
                  d.world.m==other->world.m && d.model_origin==other->model_origin &&
                  d.material_overrides()==other->material_overrides() &&
                  d.material_bindings()==other->material_bindings(),"live rail placement and material order");
            ++other;
        }
        for(const auto& [name,image]:fresh.images) {
            const auto& same=held.images.at(name);
            check(same==image || same->rgba==image->rgba,"live train display changed");
        }
    }
    check(seen>=30,"approaching train was not visible");
}

void verify_presentation_interpolation(Options options,SDL_Window* window) {
    // Exercise the road presentation worker against the independent serial
    // build on both sides of the interpolation and scenery cache boundaries.
    options.cars=100;
    options.walkers=100;
    Rig test(options,window);
    auto& sim=test.sim;
    const auto scenery_matches=[&](float fraction=1) {
        const auto reference=test.scene.build(1152,675,fraction);
        const auto clickable=test.scene.interaction_count();
        const auto& actual=test.scene.build_reused(1152,675,fraction);
        check(actual.draws.size()==reference.draws.size() && actual.images.size()==reference.images.size() &&
              actual.lights.size()==reference.lights.size() && actual.flares.size()==reference.flares.size() &&
              actual.mirrors.size()==reference.mirrors.size() && clickable==test.scene.interaction_count() &&
              actual.contacts.size()==reference.contacts.size(),
              "borrowed and independent presentation workloads");
        for(std::size_t i=0;i<actual.mirrors.size();++i) {
            const auto& a=actual.mirrors[i];
            const auto& b=reference.mirrors[i];
            check(a.camera==b.camera && a.width==b.width && a.height==b.height && a.texture==b.texture,
                  "reused glass retains live camera and projection");
        }
        for(std::size_t i=0;i<actual.draws.size();++i) {
            const auto& a=actual.draws[i];
            const auto& b=reference.draws[i];
            if(b.source.layer!=render::Layer::Scenery && b.source.layer!=render::Layer::Roads &&
               b.source.layer!=render::Layer::Cars && b.source.layer!=render::Layer::Services &&
               b.source.layer!=render::Layer::Pedestrians && b.source.layer!=render::Layer::Drivers &&
               b.source.layer!=render::Layer::Player) continue;
            check(a.source.layer==b.source.layer && a.source.id==b.source.id && a.world.m==b.world.m &&
                  a.model_origin==b.model_origin && a.receives_headlights==b.receives_headlights &&
                  a.stage==b.stage && a.mesh->materials==b.mesh->materials &&
                  a.material_overrides()==b.material_overrides() && a.material_bindings()==b.material_bindings(),
                  "scenery, traffic and cab match live placement, order and materials");
        }
        for(const auto& [name,image]:reference.images) {
            const auto& other=actual.images.at(name);
            check(other==image || other->rgba==image->rgba,"reused sign image matches independent build");
        }
        for(std::size_t i=0;i<actual.flares.size();++i)
            check(actual.flares[i].position==reference.flares[i].position &&
                  actual.flares[i].color==reference.flares[i].color &&
                  actual.flares[i].direction==reference.flares[i].direction &&
                  actual.flares[i].source.id==reference.flares[i].source.id &&
                  actual.flares[i].source.layer==reference.flares[i].source.layer,
                  "live lamp position, direction, color and ownership");
        for(std::size_t i=0;i<actual.lights.size();++i)
            check(actual.lights[i].position==reference.lights[i].position &&
                  actual.lights[i].color==reference.lights[i].color &&
                  actual.lights[i].source.layer==reference.lights[i].source.layer &&
                  actual.lights[i].source.id==reference.lights[i].source.id,"local light order");
        for(std::size_t i=0;i<actual.contacts.size();++i)
            check(actual.contacts[i].position==reference.contacts[i].position &&
                  actual.contacts[i].forward==reference.contacts[i].forward &&
                  actual.contacts[i].strength==reference.contacts[i].strength &&
                  actual.contacts[i].source.layer==reference.contacts[i].source.layer &&
                  actual.contacts[i].source.id==reference.contacts[i].source.id,"contact shadow order");
    };
    scenery_matches();
    scenery_matches();
    test.scene.cameras.select(View::Cab,sim);
    const auto main_camera=test.scene.build_reused(1152,675).camera;
    for(const auto limit:{200,1500,0}) {
        sim.options.mirror_range=limit;
        scenery_matches();
        const auto& frame=test.scene.build_reused(1152,675);
        check(frame.camera==main_camera,"mirror distance leaves main view intact");
        check(!frame.mirrors.empty(),"active cab mirror distance control");
        const float expected=limit ? std::min(static_cast<float>(limit),main_camera.far_plane) : main_camera.far_plane;
        for(const auto& mirror:frame.mirrors)
            check(mirror.camera.far_plane==expected,"live mirror range is capped by the main view");
    }
    sim.options.mirrors=!sim.options.mirrors;
    scenery_matches();
    sim.options.mirrors=!sim.options.mirrors;
    // At a fixed camera the sun, building occupancy and signals remain
    // live. Changing the shadow setting can reveal offscreen placements.
    const float original_time=sim.state().time;
    const bool original_shadows=sim.options.shadows;
    const auto original_range=sim.options.range;
    sim.options.shadows=true;
    sim.options.range=175;
    scenery_matches();
    scenery_matches();
    sim.time(21.f*3600);
    scenery_matches();
    sim.options.hidden_layers.set(render::index(render::Layer::Parked));
    sim.options.hidden_layers.set(render::index(render::Layer::Scenery));
    scenery_matches();
    sim.options.hidden_layers.reset();
    scenery_matches();
    sim.options.shadows=false;
    scenery_matches();
    sim.options.range=original_range;
    sim.options.shadows=original_shadows;
    sim.time(original_time);
    scenery_matches();
    // Change the visible sequence without advancing the simulation tick.
    // Restored placements must never inherit the draw previously in that slot.
    const auto complexity=sim.options.max_complexity;
    sim.options.max_complexity=0;
    scenery_matches();
    sim.options.max_complexity=complexity;
    scenery_matches();
    sim.options.hidden_layers.set(render::index(render::Layer::Scenery));
    scenery_matches();
    sim.options.hidden_layers.reset();
    scenery_matches();
    test.scene.cameras.select(View::Exterior,sim);
    scenery_matches();
    scenery_matches();
    test.scene.cameras.select(View::Cab,sim);
    scenery_matches();
    auto retained=test.scene.build(1152,675);
    const auto player=std::ranges::find_if(retained.draws,[](const auto& draw) {
        return draw.source.layer==render::Layer::Player;
    });
    check(player!=retained.draws.end() && player!=retained.draws.begin(),
          "scenery precedes player submission");
    check(std::none_of(player,retained.draws.end(),[](const auto& draw) {
        return draw.source.layer==render::Layer::Terrain ||
               draw.source.layer==render::Layer::Roads ||
               draw.source.layer==render::Layer::Scenery;
    }),"player submission retains authored scenery order");
    const auto player_index=static_cast<std::size_t>(player-retained.draws.begin());
    const auto retained_mesh=player->mesh;
    const auto retained_pose=player->world.m;
    sim.bus->set_gear(vehicle::Gear::Drive);
    if (sim.state().parking_brake)
        sim.bus->command(vehicle::Action::ToggleParkingBrake);
    const vehicle::Controls drive{.throttle=.5f};
    test.advance(150,drive);
    scenery_matches();
    scenery_matches(.25f);
    scenery_matches(.75f);
    ++sim.landscape.revision;
    scenery_matches();
    const auto next=test.scene.build(1152,675);
    check(!next.draws.empty() && retained.draws.size()>player_index &&
          retained.draws[player_index].mesh==retained_mesh &&
          retained.draws[player_index].world.m==retained_pose,
          "retained frame owns its player geometry");
    check(sim.state().speed>.1f,"moving interpolation fixture");
    const auto older=sim.state().transform();
    test.advance(1,drive);
    const auto previous=sim.state().transform();
    test.advance(1,drive);
    const auto current=sim.state().transform();
    check(length(sim.presentation_pose(.5f).point({}) -
                 (previous.point({})+current.point({}))*.5f)<.001f,
          "50 Hz presentation between completed player poses");
    sim.options.traffic_interval=2;
    check(length(sim.presentation_pose(.5f).point({}) -
                 (older.point({})+previous.point({}))*.5f)<.001f,
          "25 Hz player presentation matches traffic delay");
    check(sim.presentation_pose().m==current.m,"authoritative captures keep current pose");
    sim.reset(0);
    scenery_matches();
    check(sim.presentation_pose(0).m==sim.state().transform().m,
          "teleport discards presentation history");
    // Replenish after retaining both kinds. The traffic order now contains
    // cars on either side of pedestrians, including in the interpolated view.
    auto& road=sim.landscape.traffic;
    road.spawn(10,12,sim.state().position,sim.options.range);
    scenery_matches();
    road.spawn(100,100,sim.state().position,sim.options.range);
    check(std::ranges::adjacent_find(road.agents(),[](const auto& a,const auto& b) {
              return a.kind==1 && b.kind==0;
          })!=road.agents().end(),"replenishment interleaves actor kinds");
    scenery_matches(.4f);
    scenery_matches();
    road.spawn(0,100,sim.state().position,sim.options.range);
    scenery_matches();
}
}

int main(int argc,char** argv) try {
    if(argc!=3 && argc!=4) throw std::invalid_argument("usage: controls-verify GAME TEMPORARY-SAVE [CAMERA-PREVIEW.png]");
    Options o;
    o.root=argv[1];
    // This test drives a hidden window, so SDL never grants it keyboard focus.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS,"1");
    if(!SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMEPAD)) throw std::runtime_error(SDL_GetError());
    struct Quit {~Quit(){SDL_Quit();}} quit;
    std::unique_ptr<SDL_Window,decltype(&SDL_DestroyWindow)> window(
        SDL_CreateWindow("Native input test",1152,675,SDL_WINDOW_HIDDEN | (argc==4?render::desktop_backend().window_flags:0)),SDL_DestroyWindow);
    if(!window) throw std::runtime_error(SDL_GetError());
    o.controls="none";
    if(argc==4) {
        Tester rig(o,window.get());
        rig.key(SDL_SCANCODE_ESCAPE);
        rig.click(576,510);
        check(rig.ui.camera_mode,"camera preview");
        auto device=render::desktop_backend().open(window.get(),[&](const auto& file){
            return rig.sim.landscape.image(file,rig.sim.season);
        },false);
        device->render(rig.draw());
        verify_output(rig.sim.content,argv[3]);
        render::write_png(argv[3],device->capture());
        device->present();
        rig.sim.options.render_scale=50;
        rig.scene.photo.row=8;
        for(int height : {1080,1440,2160}) {
            rig.scene.photo.adjust(rig.sim,1);
            const auto image=rig.scene.capture_photo(*device);
            check(image.width==height/9*16 && image.height==height,"fixed camera dimensions");
            int w=0,h=0;
            check(SDL_GetWindowSizeInPixels(window.get(),&w,&h) && w==1152 && h==675,
                  "fixed capture leaves window alone");
            device->render(rig.draw());
            const auto preview=device->capture();
            check(preview.width==w && preview.height==h,"window preview restored after fixed photo");
            device->present();
        }
    }
    {
        auto remap=o;
        remap.controls=fs::path(argv[2]).concat(".controls");
        std::ofstream(remap.controls)<<"OMSI_NATIVE_CONTROLS 1\nkey K auto-drive 2\n"
            "key U parking 0\nkey F1 cab 0\nkey \"Left Shift\" engine 1\nkey S view 0\nkey F11 free-camera 0\n";
        Tester mapped(remap,window.get());
        check(mapped.ui.hints.format("{drive} {parking} {engine} {brake} {help} {cab}")==
                "Ctrl+K U Left Shift Down Unbound F1","automatic aliases, chords, fallback and self modifiers");
        const auto hud=mapped.draw();
        check(std::ranges::any_of(hud.ui.items,[](const auto& item){
            return item.text.contains("Ctrl+K   Drive") && item.text.contains("U   Release brake") &&
                   item.text.contains("Ctrl+F1   Devices") && !item.text.contains("Space");
        }),"departure prompt resolves the driving profile");
        mapped.key(SDL_SCANCODE_F11);
        mapped.key(SDL_SCANCODE_F11,false);
        mapped.key(SDL_SCANCODE_S);
        mapped.key(SDL_SCANCODE_S,false);
        check(mapped.scene.cameras.view==View::Free,"flight captures mapped view shortcut");
        mapped.ui.paused=true;
        mapped.key(SDL_SCANCODE_F11);
        mapped.key(SDL_SCANCODE_F11,false);
        check(mapped.ui.paused && mapped.scene.cameras.view!=View::Free,
              "mapped free camera returns while paused");
        mapped.ui.paused=false;
        mapped.ui.help=true;
        const auto help=mapped.draw();
        check(std::ranges::any_of(help.ui.items,[](const auto& i){return i.text=="Ctrl+K / 2 / 3";}),
              "controls sheet uses mapped selector");
    }
    verify_commands(o,window.get());
    {
        Tester counter(o,window.get());
        auto &sim=counter.sim;
        check(sim.desk && !sim.desk->automatic(),"Easy requires an operator");
        for(unsigned n=0;n<100 && !sim.desk->sale();++n)
            sim.desk->admit(*sim.bus,n);
        check(counter.ui.manual_sale(sim),"manual sale overlay");
        const auto view=counter.draw();
        check(std::ranges::any_of(view.ui.items,[](const auto &item){return item.text=="TICKET SALE";}) &&
              std::ranges::none_of(view.ui.items,[](const auto &item){return item.text.starts_with("Print ") ||
                      item.text.contains("Complete this sale");}),"read-only sale");
        check(!counter.ui.pointer(sim,146,286,1152,675,true) && sim.desk->sale(),"ticket overlay ignores clicks");
        auto &vars=sim.bus->machine().locals;
        const auto before=vars["cp_fahrerfenster_pos"];
        check(sim.drag("cp_fahrerfenster_opn",before>.1f?50.f:-50.f,0) &&
              before!=vars["cp_fahrerfenster_pos"],"D92 window drag");
    }
    verify_desktop(o,window.get(),argv[2]);
    verify_presentation_interpolation(o,window.get());
    verify_rail_presentation(o,window.get());
    verify_workshop(o,window.get(),std::string(argv[2])+"-workshop");
    verify_saves(o,window.get());
    verify_couplings(o,window.get());
    verify_duty(o,window.get());
    verify_hardware(o,window.get(),argv[2]);
    verify_lessons(o,window.get(),std::string(argv[2])+"-lesson");
    o.tickets="TicketPacks/Hamburg_109/Hamburg_109.otp";
    if(fs::is_regular_file(o.root/o.tickets)) {
        Tester test(o,window.get());
        test.products();
        std::cout<<"Ten-product fare panel navigation passed\n";
    }
} catch(const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
