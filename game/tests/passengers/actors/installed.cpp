#include "passengers/actors/viewer.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

int main(int argc,char** argv) try {
    using namespace openbus;
    using namespace openbus::actors;
    if (argc!=2) throw std::invalid_argument("expected installed content root");
    const Content content(argv[1]);
    Inspector view(content);
    view.load("aXYZ/man01.hum",1,0);
    Viewer ui(view);
    auto check=[](bool ok,const char* message){if (!ok) throw std::runtime_error(message);};
    auto draw=[&]{
        auto frame=ui.draw(1280,800);
        check(frame.width==1280 && frame.height==800 && frame.draws.size()>=2 &&
              !frame.ui.items.empty(),"missing controls or mesh");
        for (const auto& d:frame.draws) render::validate(*d.mesh);
        for (const auto& item:frame.ui.items)
            check(std::isfinite(item.x) && std::isfinite(item.y) &&
                  std::isfinite(item.w) && std::isfinite(item.h),"invalid overlay");
    };
    const auto click=[&](float x,float y){
        check(ui.down(x,y),"control hit");
        ui.up();
        draw();
    };
    draw();
    click(1060,145);
    check(view.actions.activity==Activity::Walk,"walk button");
    click(964,291);
    view.tick(.2f);
    check(view.running && std::abs(view.actions.cycle-.1f)<.0001f,"timed phase");
    click(1223,440);
    click(1072,440);
    check(view.actions.look && view.actions.reach,"IK toggles");
    click(1182,292);
    check(view.actions.right_handed,"handedness switch");
    click(1095,290);
    check(view.actions.umbrella,"umbrella");
    check(ui.down(1011,207),"phase slider");
    ui.move(1093,207);ui.up();draw();
    check(!view.running && std::abs(view.actions.cycle-.5f)<.01f,"phase drag");
    click(1000,736);
    check(view.manual==1 && ui.tab==1 && !view.links.synced.any(),"capture current pose");
    click(1078,93);
    check(ui.tab==2,"arm tab");
    click(950,189);
    check(view.links.locked(12),"enable pair");
    click(1169,159);
    check(view.pose.degrees[slot(11)]==view.pose.degrees[slot(12)],"paired movement");
    click(1110,736);
    check(view.pose.degrees[slot(11)]==0,"angle reset");
    for (int i=0;i<5;++i) {ui.page(i);draw();}
    const auto before=view.index;
    click(861,32);
    check(view.index!=before,"next actor");
    click(824,32);
    check(view.index==before,"previous actor");
    click(173,97);
    check(view.ratio<.01f,"alternate detail");
    ui.down(415,370);ui.move(453,340);ui.up();
    check(view.yaw!=18,"orbit");
    ui.zoom(-100);
    check(view.zoom==.5f,"bounded zoom");
    view.show_panel=view.show_joints=false;
    check(ui.draw(800,540).ui.items.empty(),"clean stage");
    bool rejected=false;
    try {view.load("Vehicles/MAN_SD202/MAN_D92.bus",1,0);}
    catch (const std::exception&) {rejected=true;}
    check(rejected,"reject unrelated content");
    std::cout<<"Installed poses, control routing and scene checks passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr<<"Installed actor test failed: "<<e.what()<<'\n';
    return 1;
}
