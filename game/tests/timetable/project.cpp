#include "../platform_fixture.hpp"
#include "timetable/commands.hpp"
#include "timetable/view.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs=std::filesystem;
namespace tt=openbus::timetable;

namespace {
void ensure(bool ok,int line) {
    if(!ok) throw std::runtime_error("timetable assertion failed on line "+std::to_string(line));
}
#define CHECK(value) ensure(bool(value),__LINE__)

template<class Work> bool rejected(Work op) {
    try {op();return false;}
    catch(const std::exception&) {return true;}
}

void write(const fs::path& file,std::string_view text) {
    fs::create_directories(file.parent_path());
    std::ofstream out(file,std::ios::binary);
    out<<text;
    if(!out) throw std::runtime_error("writing timetable fixture");
}

struct Fixture {
    fs::path tree=fs::temp_directory_path()/
        ("omsi-timetable-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path game=tree/"Content",map=game/"Maps/Town",data=map/"TTData";
    Fixture() {
        if(!fs::create_directory(tree)) throw std::runtime_error("temporary directory already exists");
        write(map/"global.cfg","[map]\n0\n0\ntown.map\n");
        write(game/"Maps/Elsewhere/global.cfg","[map]\n0\n0\nelse.map\n");
        write(map/"Holidays.txt","[holiday]\n20261228\n[holidays]\n20261227\n20270102\n");
        write(data/"Busstops.cfg","[busstop]\nPark & Gate\n0\n1\n[busstop]\nBridge <East>\n0\n2\n"
                                  "[busstop]\nCafé\n0\n3\n[busstop]\nDepot\n0\n4\n[busstop]\nCafé\n0\n5\n");
        write(data/"StnLinks.cfg","[stnlink]\n400\n1\n2\n[stnlink]\n600\n2\n3\n[stnlink]\n1200\n1\n3\n"
                                  "[stnlink]\n600\n3\n2\n[stnlink]\n400\n2\n1\n[stnlink]\n600\n5\n2\n");
        write(data/"Forward.ttp","[trip]\n\nCafé\n4\n[station_typ2]\n1\n[station_typ2]\n2\n"
                                 "[station_typ2]\n3\n[profile]\nDay\n5\n[profile]\nNight\n4\n");
        write(data/"Return.ttp","[trip]\n\nPark & Gate\n4\n[station_typ2]\n3\n[station_typ2]\n2\n"
                                "[station_typ2]\n1\n[profile]\nStandard\n5\n");
        write(data/"Track.ttr","[track_entry]\n100\n5\n4\n17\n200\n[track_entry]\n120\n3\n4\n19\n300\n");
        write(data/"Old.ttp","[trip]\nTrack\nEnd\n4\n[station]\n1\n0\nPark\n4\n0\n0\n0\n"
                             "[station]\n3\n1\nEnd\n4\n-1\n500\n300\n[profile]\nDay\n6\n");
        write(data/"Line.ttl","[userallowed]\n[priority]\n2\n[newtour]\nA\nBuses\n799\n"
                              "[addtrip]\nForward\n1\n1435\n[addtrip]\nReturn\n0\n5\n");
    }
    ~Fixture() { std::error_code ec;fs::remove_all(tree,ec); }
    openbus::Content content() const {return openbus::Content(game);}
    tt::Project create() const {return tt::Project::create(content(),map);}
};

bool errors(const tt::Project& project) {
    const auto issues=project.validate();
    return std::any_of(issues.begin(),issues.end(),[](const auto& item){return item.error;});
}

constexpr std::string_view schedule=R"(# A cycle around midnight
trip Express E "Café" 1
connect Express 3
profile Express Normal 300
copy-profile Express 0 Fast
timing Express 0 1 120 135 stop
timing Express 1 1 111 111 pass
line Local player 1
tour Local "A & B" "Town buses" weekdays,holiday,break
repeat Local 0 23:55 00:20 3 Express 0 0 Return 0 600
)";

void commands_and_assistant() {
    Fixture fixture;
    auto project=fixture.create();
    CHECK(project.next(1).size()==2 && project.next(1).front().id==2);
    CHECK(project.connect(1,3)==std::vector<tt::Id>({1,2,3}));
    CHECK(project.next(4).empty());
    CHECK(rejected([&]{project.connect(1,4);}));
    CHECK(rejected([&]{project.next(999);}));
    CHECK(rejected([&]{tt::apply(project,"line Draft\nappend Draft 9 Forward 2 10:00");}));
    CHECK(project.lines.empty());
    tt::apply(project,schedule);
    CHECK(!errors(project));
    const auto& tour=project.line("local").tours[0];
    CHECK(tour.days==671 && tour.trips.size()==6 && tour.trips[1].start==86700);
    const auto outbound=project.schedule(tour.trips[0]);
    CHECK(outbound.stops.size()==3 && outbound.stops[2].distance==1000);
    CHECK(outbound.stops[1].arrival==86220 && outbound.stops[1].departure==86235);
    const auto express=project.schedule({"Express",1,0});
    CHECK(express.stops[1].arrival==111 && express.stops[1].stopping==2);
    CHECK(project.schedule(tour.trips[1]).stops[2].arrival==87000);
    tt::apply(project,"insert-stop Express 1 1");
    CHECK(project.trip("EXPRESS").profiles[0].overrides.contains(2) && errors(project));
    tt::apply(project,"remove-stop Express 1\nauto-profile Express Derived 36 10\nset-trip Express Express2 E East");
    CHECK(!errors(project));
    CHECK(project.line("Local").tours[0].trips[0].trip=="Express2");
    CHECK(project.trip("Express2").profiles[0].overrides.contains(1));
    const auto automatic=project.schedule({"Express2",2,0});
    CHECK(automatic.stops[1].arrival==40 && automatic.stops[1].departure==50);
    CHECK(automatic.stops[2].arrival==110);
    auto parallel=project;
    tt::apply(parallel,"copy-span Express2 2 0 Express2 0 0 3");
    CHECK(!errors(parallel));
    CHECK(parallel.trip("Express2").profiles[2].duration==300);
    CHECK(parallel.schedule({"Express2",2,0}).stops[1].departure==135);
    tt::apply(parallel,"copy-span Express2 2 1 Express2 1 1 2");
    const auto shifted=parallel.schedule({"Express2",2,0});
    CHECK(shifted.stops[1].arrival==135 && shifted.stops[1].stopping==2);
    CHECK(shifted.stops[2].arrival==324);
    CHECK(rejected([&]{tt::apply(parallel,"copy-span Express2 2 0 Return 0 0 3");}));
    CHECK(rejected([&]{tt::apply(parallel,"copy-span Express2 2 0 Forward 0 0 4");}));
    CHECK(parallel.schedule({"Express2",2,0}).stops[2].arrival==324);
    tt::apply(project,"remove-profile Express2 2\nclear-timing Express2 0 1\n"
                      "set-profile Express2 0 Slow 360\nreplace Local 0 0 Express2 1 23:55");
    CHECK(!errors(project));
    CHECK(project.schedule({"Express2",0,0}).stops.back().arrival==360);
    CHECK(rejected([&]{tt::apply(project,"remove-profile Express2 0");}));
    CHECK(rejected([&]{tt::apply(project,"line \"broken");}));
    CHECK(rejected([&]{tt::apply(project,"repeat Local 0 23:00 900 999999 Forward 0 0");}));
    CHECK(rejected([&]{tt::apply(project,"days Local 0 term,break");}));
    CHECK(tt::parse_days("mon,tue,sun,holiday,term")==451);
    CHECK(tt::parse_days("799")==799 && tt::parse_days("all")==255);
    CHECK(tt::parse_time("25:00:00.5")==90000.5f);
    CHECK(rejected([]{tt::parse_time("25:60");}));
    CHECK(rejected([]{tt::parse_date("2026-02-29");}));
}

void ai_groups() {
    Fixture fixture;
    write(fixture.game/"Vehicles/Local/City.bus","mock bus");
    write(fixture.game/"Vehicles/Local/Car.ovh","mock car");
    write(fixture.game/"Trains/Local.zug","mock consist");
    write(fixture.map/"ailists.cfg",
          "[aigroup_2]\nNormalCars\n\nVehicles\\Local\\Car.ovh\t3\n[end]\n"
          "[aigroup_depot]\nBuses\nTown\n[aigroup_depot_typgroup_2]\nVehicles\\Local\\City.bus\n"
          "1001\tAB-12\tWhite\t20261101\t\n[end]\n"
          "[aigroup_2]\nSuburban\n\nTrains\\Local.zug\n[end]\n");
    auto project=fixture.create();
    const auto installed=project.installed_groups();
    CHECK(installed.groups.size()==3);
    CHECK(installed.find("normalcars")->members[0].weight==3);
    CHECK(installed.find("BUSES")->members[0].first==20261101);
    const auto base=tt::load(fixture.content(),fixture.map);
    CHECK(!base->ai);
    tt::apply(project,R"(import-group Buses
replace-bus Buses 0 Vehicles/Local/City.bus 7002 WB-1 "Park Red" 20261103 20261231
depot-bus Buses Vehicles/Local/City.bus 7003 "" "" 20270101
)");
    CHECK(!errors(project));
    const auto manifest=fixture.tree/"fleet.omt";
    project.save(manifest);
    const auto selected=tt::load(fixture.content(),fixture.map,{},manifest);
    CHECK(selected->ai && selected->ai->groups.size()==1);
    CHECK(selected->ai->find("busES")->members.size()==2);
    CHECK(!selected->ai->cars() && !selected->ai->find("Suburban"));
    auto merged=installed;
    merged.overlay(*selected->ai);
    CHECK(merged.cars()->members[0].weight==3);
    CHECK(merged.group("Buses").members[0].paint=="Park Red");
    CHECK(merged.group("Buses").members[1].first==20270101);
    CHECK(merged.find("Suburban")->members[0].file=="Trains/Local.zug");
    CHECK(selected->lines==base->lines);
    CHECK(rejected([&]{(void)selected->file("ailists.cfg");}));
    tt::apply(project,R"(import-group NormalCars
replace-member NormalCars 0 Vehicles/Local/Car.ovh 6
member NormalCars Vehicles/Local/Unknown.ovh 5
group Express weighted
member Express Trains/Local.zug 2
import-line Line Practice
set-group Buses City Town
)");
    CHECK(project.line("Practice").tours[0].group=="City");
    CHECK(!errors(project) && project.validate().size()==1);
    project.save(manifest);
    const auto revised=tt::load(fixture.content(),fixture.map,{},manifest);
    CHECK(revised->project_id!=selected->project_id);
    CHECK(selected->ai->find("Buses") && !selected->ai->find("City"));
    CHECK(revised->ai->find("City") && revised->ai->cars()->members.size()==2);
    CHECK(revised->ai->find("Express")->members[0].weight==2);
    const auto reopened=tt::Project::open(fixture.content(),manifest);
    CHECK(project.ai.encode()==reopened.ai.encode());
    CHECK(project.installed_groups().find("Buses")->members[0].number=="1001");
    tt::ViewOptions settings;
    settings.page=tt::Page::Fleet;
    tt::Workbench panel(reopened,settings);
    panel.frame(936,585);
    panel.press(421,270);
    CHECK(panel.typing());
    panel.backspace(true);
    panel.text("replace-bus City 0 Vehicles/Local/City.bus 7700");
    panel.accept();
    CHECK(panel.project().ai.find("City")->members.front().number=="7700");
    panel.undo();
    CHECK(panel.project().ai.find("City")->members.front().number=="7002");
    for(const auto* command:{
            "remove-member NormalCars 0", // missing stock is the only remaining member
            "replace-member NormalCars 0 Vehicles/../Local/Car.ovh 4",
            "replace-member NormalCars 0 Vehicles/Local/Car.sh 4",
            "member NormalCars Trains/Local.zug 4",
            "member NormalCars Vehicles/Local/Car.ovh 0",
            "replace-bus City 0 Vehicles/Local/City.bus 11 A B 20270203 20270101",
            "clear-group City",
            "group PKW weighted\nmember PKW Vehicles/Local/Car.ovh 2"}) {
        auto broken=project;
        tt::apply(broken,command);
        CHECK(errors(broken));
        CHECK(rejected([&]{broken.save(manifest);}));
    }
    CHECK(rejected([&]{tt::apply(project,"depot-bus City Vehicles/Local/City.bus 1 A B 20270229");}));
    CHECK(rejected([&]{tt::apply(project,"member City Vehicles/Local/Car.ovh 1");}));
    tt::apply(project,"remove-member NormalCars 1\nremove-group Express");
    CHECK(!errors(project) && project.validate().empty());
    const auto bad=fixture.tree/"bad.cfg";
    write(bad,"[aigroup_2]\nX\n\nVehicles/Local/Car.ovh\t2\n");
    CHECK(rejected([&]{tt::AiList::read(bad);}));
    write(bad,"[mystery]\n1\n");
    CHECK(rejected([&]{tt::AiList::read(bad);}));
    const auto update=fixture.map/"Chrono/A";
    write(update/"Chrono.cfg","[startdate]\n20261230\n");
    write(update/"ailists_#upd.cfg","[aigroup_2]\nNormalCars\n\nVehicles\\Local\\Car.ovh\t9\n[end]\n");
    auto dated=tt::Project::create(fixture.content(),fixture.map,tt::parse_date("2027-01-01"));
    CHECK(dated.installed_groups().cars()->members[0].weight==9);
    CHECK(dated.installed_groups().find("Buses")->members[0].number=="1001");
}

void track_authoring() {
    Fixture fixture;
    std::string terrain(4+61*61*4,'\0');
    terrain[0]=60;
    write(fixture.map/"town.map.terrain",terrain);
    write(fixture.game/"Splines/Road.sli","[path]\n0\n0\n0.1\n3\n0\n[path]\n0\n-3\n0.1\n3\n1\n"
                                          "[path]\n1\n4\n0.1\n1\n2\n");
    write(fixture.game/"Scenery/Stop.sco","[onlyeditor]\n[busstop]\n");
    const auto marker=[](int id,int z,const std::string& name,int yaw=0,int height=0) {
        return "[object]\n0\nScenery\\Stop.sco\n"+std::to_string(id)+"\n12\n"+std::to_string(z)+"\n"+
               std::to_string(height)+"\n"+std::to_string(yaw)+"\n0\n0\n1\n"+name+"\n";
    };
    write(fixture.map/"town.map",
          "[version]\n14\n[terrain]\n"
          "[spline]\n0\nSplines\\Road.sli\n10\n0\n11\n10\n0\n10\n0\n50\n0\n0\n0\n0\n0\n0\n0\n0\n\n"
          "[spline]\n0\nSplines\\Road.sli\n11\n10\n0\n10\n0\n60\n0\n50\n0\n0\n0\n0\n0\n0\n0\n0\n\n"+
          marker(1,16,"Park")+marker(2,55,"Bridge")+marker(3,101,"Depot")+marker(4,85,"Reverse",180)+
          marker(5,70,"Upper deck",0,10));
    write(fixture.data/"StnLinks.cfg",
          "[StnLink]\n39\n1\n2\n2\n2\n6\n45\n0\n0\n[StnLink_entry]\n10\n0\n0\n50\n-1\n0\n0\n"
          "[StnLink]\n46\n2\n3\n2\n2\n45\n41\n0\n1\n[StnLink_entry]\n10\n0\n0\n50\n-1\n0\n0\n"
          "[StnLink_entry]\n11\n0\n0\n50\n-1\n0\n0\n");
    write(fixture.data/"Original.ttr",
          "[track_entry]\n10\n0\n0\n17\n50\n1\n4\n[track_entry]\n11\n0\n0\n19\n50\n0\n");
    auto project=fixture.create();
    CHECK(project.paths(0).size()==4 && project.markers(0).size()==5);
    CHECK(rejected([&]{project.path(0,10,2);})); // pedestrian path
    CHECK(rejected([&]{project.path(1,10,0);}));
    tt::apply(project,"route-track Search 0 1 0 2 0 3");
    CHECK(project.track("Search").paths.size()==2);
    CHECK(project.track("Search").paths[0].lane.object==10);
    CHECK(project.track("Search").paths[1].lane.object==11);
    CHECK(rejected([&]{tt::apply(project,"route-track Backwards 0 3 0 1");}));
    CHECK(rejected([&]{tt::apply(project,"route-track Upstairs 0 1 0 5");}));
    CHECK(rejected([&]{tt::apply(project,"route-track Missing 0 1 0 6");}));
    CHECK(rejected([&]{tt::apply(project,"route-track Loop 0 1 0 1");}));
    auto express=project;
    tt::apply(express,"route-trip Direct Route 4 Depot 0 1 0 3\nprofile Direct Day 120");
    CHECK(!errors(express) && express.trip("Direct").stops.size()==2);
    CHECK(express.trip("Direct").stops.back().id==3 && express.track("Route").paths.size()==2);
    CHECK(rejected([&]{tt::apply(express,"route-trip Isolated Nowhere 4 Depot 0 1 0 4");}));
    CHECK(!express.find_track("Nowhere"));
    tt::apply(project,"remove-track Search");
    tt::apply(project,"track Short\nappend-path Short 0 10 0");
    const auto next=project.next_paths(project.track("Short"));
    CHECK(next.size()==1 && next[0].lane.object==11);
    tt::apply(project,"append-path Short 0 11 0\ntrack-trip Test 4 Depot Short\ncollect-stops Test\n"
                       "auto-profile Test Quick 36 10\nline A\ntour A All Fleet daily\nappend A 0 Test 0 25:00");
    CHECK(!errors(project));
    const auto& stops=project.trip("Test").stops;
    CHECK(stops.size()==3 && stops[0].id==1 && stops[1].id==2 && stops[2].id==3);
    CHECK(stops[1].entry==0 && std::abs(stops[1].along-45)<.01f);
    CHECK(stops[2].entry==1 && std::abs(stops[2].distance-91)<.01f);
    CHECK(std::abs(stops[2].lateral-2)<.01f);
    CHECK(rejected([&]{tt::apply(project,"track-stop Test 0 1");}));
    CHECK(rejected([&]{tt::apply(project,"replace-track-stop Test 1 0 4");}));
    CHECK(rejected([&]{tt::apply(project,"replace-track-stop Test 1 0 5");}));
    const auto first=project.schedule({"Test",0,0});
    CHECK(first.stops[0].arrival==0 && first.stops[1].arrival==4 && first.stops[1].departure==14);
    CHECK(first.stops.back().departure==19);
    const auto map=project.preview(project.track("Short"));
    CHECK(map.lanes.size()==2 && map.positions.size()==3 && map.stops.size()==3);
    CHECK(std::abs(map.positions[2].z-101)<.01f);
    tt::ViewOptions settings;
    settings.page=tt::Page::Tracks;
    tt::Workbench panel(project,settings);
    panel.frame(936,585);
    panel.press(401,207);
    const auto& rows=panel.frame(936,585).ui.items;
    CHECK(std::any_of(rows.begin(),rows.end(),[](const auto& row){return row.text=="Bridge";}));
    panel.press(410,307);
    CHECK(panel.typing());
    panel.escape();
    panel.execute("track-trip Return 4 Depot Short");
    panel.frame(936,585);
    panel.press(820,470);
    CHECK(panel.project().trips.back().stops.size()==3);
    auto edited=project;
    tt::apply(edited,"remove-path Short 0");
    CHECK(errors(edited));
    tt::apply(edited,"insert-path Short 0 0 10 0\nremove-track-stop Test 1\ninsert-track-stop Test 1 0 2 0");
    CHECK(!errors(edited) && edited.trip("Test").profiles[0].overrides.at(2).arrival==19);
    tt::apply(edited,"replace-path Short 1 0 11 1");
    CHECK(errors(edited)); // reverse path goes the wrong way
    tt::apply(project,"import-track Original Clone\nimport-trip Forward Copy\nderive-track Copy Derived\n"
                       "assign-track Copy Derived\nset-track Derived East");
    CHECK(project.track("East").paths.size()==2 && project.trip("Copy").track=="East");
    CHECK(project.track("Clone").paths[0].allowed==std::vector<int>{4});
    CHECK(!errors(project));
    const auto file=fixture.tree/"drive.omt";
    project.save(file);
    const auto view=tt::load(fixture.content(),fixture.map,{},file);
    CHECK(view->definitions(".ttr").size()==5);
    const auto opened=tt::Project::open(fixture.content(),file);
    CHECK(opened.find_track("clone")->paths[0].ordinal==17);
    CHECK(opened.find_track("clone")->paths[0].allowed==std::vector<int>{4});
    openbus::ScheduleSelection select;
    select.timetable=view;
    auto result=openbus::Schedule::load(view->file("A.ttl"),select);
    CHECK(result.tracks.size()==1 && result.tracks[0].paths.size()==2);
    CHECK(result.stops.size()==3 && std::abs(result.stops[1].arrival-90004)<.01f);
    CHECK(result.tracks[0].stations[2].entry==1 && std::abs(result.tracks[0].stations[2].along-41)<.01f);
    tt::apply(project,"remove-track Short");
    CHECK(errors(project));
    write(fixture.data/"Unchanged.ttp","[trip]\nOriginal\nDepot\n4\n[station]\n3\n1\nDepot\n0\n2\n91\n41\n"
                                          "[profile]\nDay\n1\n");
    auto inherited=fixture.create();
    tt::apply(inherited,"import-track Original");
    CHECK(!errors(inherited));
    tt::apply(inherited,"remove-path Original 1");
    CHECK(errors(inherited));
}

void validation() {
    Fixture fixture;
    auto project=fixture.create();
    for(const auto* bad:{"timing Forward 0 1 260 190 stop",
            "timing Forward 0 1 190 260 pass","remove-profile Forward 1",
            "set-profile Forward 1 X 0","replace-stop Forward 1 4",
            "replace-stop Forward 1 999","set-trip Forward ../file 1 End",
            "copy-profile Forward 0 \"[profile]\"","line Empty"}) {
        auto trial=project;
        tt::apply(trial,"import-trip Forward");
        tt::apply(trial,bad);
        CHECK(errors(trial));
        CHECK(rejected([&]{trial.save(fixture.tree/"rejected.omt");}));
        CHECK(!fs::exists(fixture.tree/"rejected.omt.data"));
    }
    auto duplicate=fixture.create();
    tt::apply(duplicate,"import-trip Forward");
    auto& profiles=duplicate.trip("Forward").profiles;
    profiles[1].name=profiles[0].name;
    const auto issues=duplicate.validate();
    CHECK(std::any_of(issues.begin(),issues.end(),[](const auto& issue){
        return issue.message.find("repeated profile label")!=std::string::npos;
    }));
    tt::apply(project,"import-line Line Edited\nimport-trip Old Legacy");
    CHECK(!errors(project));
    CHECK(project.schedule({"Legacy",0,0}).tracks.front().paths.size()==2);
    CHECK(rejected([&]{tt::apply(project,"remove-stop Legacy 1");}));
    tt::apply(project,"insert Edited 0 1 Return 0 23:56");
    CHECK(errors(project));
    tt::apply(project,"remove-entry Edited 0 1\nshift Edited 0 4\nset-tour Edited 0 Weekday Fleet 31");
    CHECK(!errors(project));
    tt::apply(project,"replace Edited 0 1 Forward 1 00:05");
    CHECK(!errors(project) && !project.validate().empty()); // separate terminals
    tt::apply(project,"clear-tour Edited 0");
    CHECK(errors(project));
    tt::apply(project,"remove-line Edited");
    CHECK(!errors(project));
}

void persistence() {
    Fixture fixture;
    auto content=fixture.content();
    auto project=fixture.create();
    tt::apply(project,schedule);
    project.import_trip("Old","Original track");
    const auto file=fixture.tree/"test.omt";
    project.save(file);
    const auto meta=tt::descriptor(content,file);
    CHECK(meta.map=="Town" && !meta.date && meta.revision.size()==16);
    const auto base=tt::load(content,fixture.map);
    CHECK(base->project_id.empty() && base->lines.size()==1);
    const auto overlay=tt::load(content,fixture.map,{},file);
    CHECK(overlay->project_id==meta.revision && overlay->lines.size()==2);
    CHECK(overlay->file("return.ttp")==base->file("Return.ttp"));
    CHECK(rejected([&]{base->file("Express.ttp");}));
    CHECK(rejected([&]{overlay->file("../Forward.ttp");}));
    openbus::ScheduleSelection selection;
    selection.timetable=overlay;
    const auto result=openbus::Schedule::load(overlay->file("LOCAL.ttl"),selection);
    CHECK(result.stops.size()==3 && result.stops[1].arrival==86220 && result.stops[1].departure==86235);
    const auto legacy=openbus::Schedule::load(overlay->file("Original track.ttp"),selection);
    CHECK(legacy.tracks.front().paths[1].object==120 && legacy.stops.back().arrival==360);
    auto copy=tt::Project::open(content,file);
    fs::create_directory(fixture.tree/"other");
    const auto moved=fixture.tree/"other/copy.omt";
    copy.save(moved);
    CHECK(tt::descriptor(content,moved).revision==meta.revision);
    tt::apply(copy,"shift Local 0 30");
    copy.save(file);
    CHECK(tt::descriptor(content,file).revision!=meta.revision);
    const auto current_revision=tt::descriptor(content,file).revision;
    auto wrong_date=tt::Project::create(content,fixture.map,tt::parse_date("2026-12-28"));
    tt::apply(wrong_date,"import-line Line");
    wrong_date.save(fixture.tree/"other-date.omt");
    CHECK(rejected([&]{wrong_date.save(file);}));
    CHECK(tt::descriptor(content,file).revision==current_revision && !tt::descriptor(content,file).date);
    const auto elsewhere=fixture.game/"Maps/Elsewhere";
    fs::copy(fixture.data,elsewhere/"TTData",fs::copy_options::recursive);
    auto wrong_map=tt::Project::create(content,elsewhere);
    tt::apply(wrong_map,"import-line Line");
    wrong_map.save(fixture.tree/"other-map.omt");
    CHECK(rejected([&]{wrong_map.save(file);}));
    CHECK(tt::descriptor(content,file).revision==current_revision && tt::descriptor(content,file).map=="Town");
    // A running session still names the previous complete revision.
    CHECK(openbus::Schedule::load(overlay->file("Local.ttl"),selection).stops[0].departure==86100);
    selection.timetable=tt::load(content,fixture.map,{},file);
    CHECK(openbus::Schedule::load(selection.timetable->file("Local.ttl"),selection).stops[0].departure==86130);
    CHECK(rejected([&]{tt::load(content,"Maps/Elsewhere",{},file);}));
    CHECK(rejected([&]{tt::load(content,fixture.map,tt::parse_date("2026-05-01"),file);}));
    CHECK(rejected([&]{copy.save(fixture.game/"test.omt");}));
    CHECK(rejected([&]{copy.export_data(fixture.game/"Side");}));
    CHECK(rejected([&]{copy.save(fixture.tree/"test.omt.data/new.omt");}));
    CHECK(rejected([&]{copy.save(fixture.tree/"unsafe.txt");}));
    if (openbus::fixtures::symlink(fixture.game,fixture.tree/"alias",true))
        CHECK(rejected([&]{copy.save(fixture.tree/"alias/escape.omt");}));
    if (openbus::fixtures::symlink(file,fixture.tree/"alias.omt"))
        CHECK(rejected([&]{tt::load(content,fixture.map,{},fixture.tree/"alias.omt");}));
    write(fixture.tree/"unrelated.omt","unrelated");
    CHECK(rejected([&]{copy.save(fixture.tree/"unrelated.omt");}));
    CHECK(openbus::read_text(fixture.tree/"unrelated.omt")=="unrelated");
    copy.export_data(fixture.tree/"Export");
    CHECK(fs::exists(fixture.tree/"Export/Express.ttp") && !fs::exists(fixture.tree/"Export/Return.ttp"));
    CHECK(rejected([&]{copy.export_data(fixture.tree/"Export");}));
    write(selection.timetable->file("Local.ttl"),"[userallowed]\n");
    CHECK(rejected([&]{tt::load(content,fixture.map,{},file);}));
    CHECK(rejected([&]{copy.save(file);}));
    const auto dated=tt::Project::create(content,fixture.map,tt::parse_date("2026-12-28"));
    auto changed=dated;
    tt::apply(changed,"import-line Line");
    const auto dated_file=fixture.tree/"dated.omt";
    changed.save(dated_file);
    CHECK(tt::descriptor(content,dated_file).date==dated.service_date());
    CHECK(tt::load(content,fixture.map,dated.service_date(),dated_file)->lines.size()==1);
    CHECK(rejected([&]{tt::load(content,fixture.map,{},dated_file);}));
}

void diagram() {
    Fixture fixture;
    auto project=fixture.create();
    tt::apply(project,schedule);
    const auto day=tt::parse_date("2026-12-28");
    const auto chart=project.diagram("Local","Express",day);
    CHECK(chart.runs.size()==6 && chart.rows.size()==3 && chart.omitted==0 && !chart.unmatched);
    CHECK(chart.runs[0].calls[1].arrival==86220 && chart.runs[0].calls[1].departure==86235);
    CHECK(chart.runs[1].calls.front().row==2 && chart.runs[1].calls.back().row==0);
    const auto xml=chart.svg();
    CHECK(xml.find("Bridge &lt;East&gt;")!=xml.npos && xml.find("Park &amp; Gate")!=xml.npos);
    CHECK(xml.find("24:05")!=xml.npos && xml.find("A &amp; B")!=xml.npos);
    const auto output=fixture.tree/"line.svg";
    project.save_diagram(chart,output);
    CHECK(openbus::read_text(output)==xml);
    CHECK(rejected([&]{project.save_diagram(chart,output);}));
    CHECK(rejected([&]{project.save_diagram(chart,fixture.game/"line.svg");}));
    tt::apply(project,"days Local 0 weekdays,term");
    CHECK(rejected([&]{project.diagram("Local","Express",day);}));
    CHECK(project.diagram("Local","Express",tt::parse_date("2027-01-04")).runs.size()==6);
    tt::apply(project,"import-line Line");
    const auto overnight=project.diagram("Line","Forward");
    CHECK(overnight.runs[1].calls.front().arrival==86700);
}

void workbench() {
    Fixture fixture;
    tt::ViewOptions options;
    options.file=fixture.tree/"ui.omt";
    tt::Workbench view(fixture.create(),options);
    const auto shows=[&](std::string_view label) {
        const auto& items=view.frame(1280,800).ui.items;
        return std::any_of(items.begin(),items.end(),[&](const auto& item){return item.text.find(label)!=item.text.npos;});
    };
    CHECK(!view.dirty() && shows("Start a service"));
    view.press(305,347);
    CHECK(view.dirty() && shows("Tour A") && view.project().lines.size()==1);
    view.press(286,221);
    CHECK(view.project().lines[0].tours[0].days==798);
    view.undo();
    CHECK(view.project().lines[0].tours[0].days==799);
    view.page(tt::Page::Trips);
    CHECK(shows("Choose a trip definition"));
    view.press(300,250);
    CHECK(view.project().trips.size()==1 && shows("Bridge <East>"));
    view.press(382,365);
    CHECK(view.typing() && shows("Timing"));
    view.backspace(true);
    view.text("timing Forward 0 1 105 125 stop");
    view.accept();
    CHECK(shows("00:01:45") && shows("00:02:05"));
    view.save();
    CHECK(!view.dirty() && fs::is_regular_file(options.file));
    view.command("set-profile Forward 0 \"Cafè");
    view.backspace();
    view.text("é\" 300");
    view.accept();
    CHECK(view.dirty() && view.project().trips[0].profiles[0].name=="Café");
    view.undo();
    CHECK(!view.dirty());
    view.undo(true);
    CHECK(view.dirty());
    view.page(tt::Page::Diagram);
    CHECK(shows("SERVICE DAY"));
    view.wheel(4,true);
    for(const auto& item:view.frame(936,585).ui.items)
        CHECK(std::isfinite(item.x+item.y+item.w+item.h));
    view.page(tt::Page::Checks);
    CHECK(shows("Ready to publish"));
    view.execute("remove-line Line");
    view.execute("remove-trip Forward");
    CHECK(shows("Review required"));
    view.quit();
    CHECK(view.dialog==tt::Dialog::Confirm && view.running);
    view.escape();
    view.help();
    CHECK(shows("Workbench shortcuts"));
    view.accept();
    view.quit();
    CHECK(shows("Discard edits"));
    view.press(950,452);
    CHECK(!view.running);
}

} // namespace

int main() {
    try {commands_and_assistant();ai_groups();track_authoring();validation();persistence();diagram();workbench();}
    catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
