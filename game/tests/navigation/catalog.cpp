#include "navigation/catalog.hpp"
#include "navigation/autodrive.hpp"
#include "navigation/recovery.hpp"
#include "navigation/service_day.hpp"
#include "app/route.hpp"
#include "app/multiplayer.hpp"
#include "app/scheduled_traffic.hpp"
#include "assets/rail.hpp"
#include "platform/platform.hpp"

#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace openbus;
namespace fs = std::filesystem;

namespace {
void require(bool value,int line) {
    if(!value) throw std::runtime_error("catalog assertion failed on line "+std::to_string(line));
}
#define CHECK(value) require(bool(value),__LINE__)

void write(const fs::path& file,std::string_view text) {
    fs::create_directories(file.parent_path());
    std::ofstream out(file,std::ios::binary);
    out << text;
    if(!out) throw std::runtime_error("failed to create test fixture");
}

struct Fixture {
    fs::path root=fs::temp_directory_path()/
        ("omsi-navigation-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path map=root/"Maps/Town";
    fs::path tt=map/"TTData";
    Fixture() {
        if(!fs::create_directory(root)) throw std::runtime_error("test directory already exists");
        write(map/"global.cfg",
              "[map]\n0\n0\nroad.map\n[entrypoints]\n3\n"
              "0\n8\n0\n11\n0\n15\n0\n1\n0\n0\n0\nOpposite side\n"
              "0\n9\n0\n11\n0\n2\n0\n0\n0\n1\n0\nRight direction\n"
              "0\n10\n0\n11\n12\n15\n0\n0\n0\n1\n0\nAbove\n");
        // Third entry is an otherwise ideal match on an elevated road.
        std::string grid(4+61*61*4,'\0');
        grid[0]=60;
        write(map/"road.map.terrain",grid);
        write(root/"Splines/road.sli","[path]\n0\n1\n0\n2.7\n0\n");
        write(root/"Scenery/stop.sco","[onlyeditor]\n[busstop]\n");
        write(map/"road.map",
              "[version]\n14\n[terrain]\n"
              "[spline]\n0\nSplines\\road.sli\n41\n0\n0\n10\n0\n0\n0\n60\n0\n0\n0\n0\n0\n0\n0\n0\n\n"
              "[object]\n0\nScenery\\stop.sco\n42\n12\n15\n0\n0\n0\n0\n7\nWest\n2\n1\n\n25\n1\nA\n"
              "[object]\n0\nScenery\\stop.sco\n43\n12\n55\n0\n0\n0\n0\n7\nEast\n2\n1\n\n25\n1\nA\n");
        write(tt/"Busstops.cfg","[busstop]\nWest\n0\n42\n[busstop]\nEast\n0\n43\n");
        write(tt/"StnLinks.cfg","[stnlink]\n40\n42\n43\n1\n1\n15\n55\n0\n0\n"
                                "[stnlink_entry]\n41\n0\n0\n60\n");
        write(tt/"Outbound.ttp","[trip]\n\nEast\n9\n[station_typ2]\n42\n[station_typ2]\n43\n"
                                "[profile]\nDay\n7\n[profile]\nNight\n4\n");
        write(tt/"9.TTL","[userallowed]\n[newtour]\nA\nTown buses\n31\n"
                         "[addtrip]\nOutbound\n1\n1439\n[addtrip]\nAbsent\n0\n1445\n"
                         "[addtrip]\nOutbound\n1\n1500\n[addtrip]\nAbsent\n0\n1505\n"
                         "[newtour]\nB\nTown buses\n96\n[addtrip]\nOutbound\n0\n305\n");
        write(tt/"Depot.ttl","[newtour]\n1\nStaff\n1\n[addtrip]\nOutbound\n9\n0\n");
        write(tt/"Broken.ttl","[newtour]\nA\nStaff\nnot-a-day-mask\n");
    }
    ~Fixture() { std::error_code ec; fs::remove_all(root,ec); }
};

void export_vectors() {
    Fixture source, output;
    app::Options options;
    write(source.tt/"Depot.ttl","[newtour]\nDepot only\nStaff\n31\n[addtrip]\nOutbound\n1\n33\n");
    write(source.tt/"Short.ttp","[trip]\n\nEast\n8\n[station_typ2]\n42\n[station_typ2]\n43\n[profile]\nDay\n4\n");
    write(source.tt/"Short.ttl","[newtour]\nAI\nStaff\n31\n[addtrip]\nShort\n0\n120\n");
    write(source.root/"Vehicles/Bus/Town.hof",
          "[name]\nTown\n[addterminus_list]\n{normal}\t12\tEast\n[end]\n"
          "[infosystem_trip]\n90002\nEastbound\n12\nXXX\n"
          "[infosystem_busstop_list]\n2\nWest\nEast\n"
          "[infosystem_trip]\n90004\nOther origin\n12\n9\n"
          "[infosystem_busstop_list]\n2\nMarket\nEast\n"
          "[infosystem_trip]\n90003\nWestbound\n13\n9\n");
    options.map="Town";
    options.export_map=output.root/"town.json";
    app::export_network_map(Content(source.root),options);
    std::ifstream input(options.export_map);
    std::string json{std::istreambuf_iterator<char>(input),{}};
    CHECK(json.contains("\"roads\":[[["));
    CHECK(json.contains("\"paths\":[[["));
    CHECK(json.contains("\"name\":\"West\""));
    CHECK(json.contains("\"name\":\"East\""));
    CHECK(json.contains("Outbound") && !json.contains("Absent"));
    CHECK(!json.contains("Short") && !json.contains("Depot only"));
    CHECK(json.find("Outbound")==json.rfind("Outbound"));
    CHECK(json.contains("\"ibis\":[{\"line\":900,\"route\":2,\"destination\":12}]"));
    CHECK(json.contains("\"departures\":[{\"time\":18300,\"days\":96,\"profile\":0"));
    CHECK(json.contains("\"time\":86340,\"days\":31,\"profile\":1"));
    CHECK(json.contains("\"time\":90000,\"days\":31,\"profile\":1"));
    CHECK(json.contains("\"name\":\"East\",\"arrival\":240"));
    CHECK(json.contains("\"name\":\"East\",\"arrival\":420"));
    write(source.tt/"Short.ttl","[userallowed]\n[newtour]\nA\nStaff\n31\n[addtrip]\nShort\n0\n120\n");
    write(source.tt/"Short.ttp","[trip]\n\nEast\n8\n[station_typ2]\n42\n[profile]\nDay\n4\n");
    // A broken second leg must not remove the first leg or the trip.
    write(source.tt/"Outbound.ttp","[trip]\n\nWest\n9\n[station_typ2]\n42\n[station_typ2]\n43\n"
          "[station_typ2]\n42\n[profile]\nDay\n7\n[profile]\nNight\n4\n");
    std::ofstream(source.tt/"StnLinks.cfg",std::ios::app)
        << "[stnlink]\n40\n43\n42\n1\n1\n15\n55\n0\n-2\n[stnlink_entry]\n41\n0\n0\n60\n";
    options.export_map=output.root/"gap.json";
    app::export_network_map(Content(source.root),options);
    std::ifstream partial(options.export_map);
    std::string gap{std::istreambuf_iterator<char>(partial),{}};
    CHECK(!gap.contains("Short"));
    CHECK(gap.contains("Outbound") && gap.contains("\"paths\":[[["));
    CHECK(gap.find("\"name\":\"West\"")!=gap.rfind("\"name\":\"West\""));
    write(source.tt/"StnLinks.cfg",
          "[stnlink]\n40\n42\n43\n1\n1\n15\n55\n0\n1\n"
          "[stnlink_entry]\n41\n0\n0\n60\n[stnlink_entry]\n41\n0\n-1\n60\n"
          "[stnlink]\n40\n43\n42\n1\n1\n15\n55\n0\n-2\n[stnlink_entry]\n41\n0\n0\n60\n");
    options.export_map=output.root/"missing-tile.json";
    app::export_network_map(Content(source.root),options);
    std::ifstream missing(options.export_map);
    std::string bad_tile{std::istreambuf_iterator<char>(missing),{}};
    CHECK(bad_tile.contains("Outbound") && bad_tile.contains("\"paths\":[]"));
}

void scheduled_deadlock() {
    Fixture f;
    // Two independent tours use the same strip of road in opposite directions.
    std::ofstream(f.map/"road.map",std::ios::app)
        << "[spline]\n0\nSplines\\road.sli\n44\n0\n0\n12\n0\n70\n180\n60\n0\n0\n0\n0\n0\n0\n0\n0\n\n";
    std::ofstream(f.tt/"StnLinks.cfg",std::ios::app)
        << "[stnlink]\n40\n43\n42\n1\n1\n15\n55\n0\n0\n[stnlink_entry]\n44\n0\n0\n60\n";
    write(f.tt/"Inbound.ttp","[trip]\n\nWest\n9\n[station_typ2]\n43\n[station_typ2]\n42\n[profile]\nDay\n1\n");
    write(f.tt/"9.TTL","[userallowed]\n[newtour]\nA\nTown buses\n31\n[addtrip]\nOutbound\n0\n600\n"
                       "[newtour]\nB\nTown buses\n31\n[addtrip]\nInbound\n0\n600\n");
    const Content content(f.root);
    assets::Library library(content);
    app::Selection selection;
    selection.map=f.map;
    app::Options options;
    vehicle::Config config;
    config.bus=fs::path(__FILE__).parent_path().parent_path()/"vehicle/test.bus";
    config.position={60,0,35};
    config.time=36000;
    options.date=config.date;
    options.time=config.time;
    vehicle::Bus player(config);
    app::Landscape scene(content,selection,options,library);
    scene.stream(config.position);
    app::ScheduledTraffic traffic;
    traffic.start(content,selection,options,scene,player);
    auto observer=app::traffic_player(player);
    const auto& buses=traffic.buses();
    CHECK(buses.size()==2 && buses[0].tour==0 && buses[1].tour==1);
    const auto first=buses[0].id,second=buses[1].id;
    // A player between the tours must keep both waiting beyond the timeout.
    observer.position={11,0,35};
    observer.head.transform=Mat4::translation(observer.position);
    for(int tick=1;tick<=1500;++tick) {
        observer.time=config.time+float(tick)*.02f;
        traffic.step(.02f,scene,observer);
        CHECK(buses.size()==2 && buses[0].transform.point({}).z<30 &&
              buses[1].transform.point({}).z>40);
    }
    CHECK(buses[0].stopped && buses[1].stopped);
    observer=app::traffic_player(player);
    traffic.step(0,scene,observer);
    int stationary=0;
    bool released=false;
    for(int tick=1;tick<=3000;++tick) {
        observer.time=config.time+float(tick)*.02f;
        traffic.step(.02f,scene,observer);
        CHECK(buses.size()==2 && buses[0].id==first && buses[1].id==second);
        if(!released) {
            if(buses[0].speed==0 && buses[1].speed==0)
                ++stationary;
            else {
                if(stationary>10) {
                    CHECK(stationary>=499 && buses[0].speed>0 && buses[1].speed==0);
                    released=true;
                }
                stationary=0;
            }
        }
        if(released && buses[0].boarding && buses[1].boarding &&
           buses[0].transform.point({}).z>buses[1].transform.point({}).z+11.5f)
            return;
    }
    throw std::runtime_error("opposing scheduled buses failed to reach their stops");
}

void rail_offsets() {
    Fixture f;
    const auto cars=f.root/"Vehicles/Rail";
    const std::string common="[type]\n2\n[boogies]\n1.2\n[coupling_back]\n0\n-6\n1\n";
    const std::string front="[coupling_front]\n0\n-30\n1\n";
    write(cars/"coach.ovh",common+"[coupling_front]\n0\n6\n1\n");
    write(cars/"offset.ovh",common+front+"[model]\nfront.cfg\n[couple_back]\ncoach.ovh\ntrue\n");
    write(cars/"missing.ovh",common);
    write(cars/"duplicate.ovh",common+front+front);
    write(cars/"long.ovh",common+"[coupling_front]\n0\n-90\n1\n");
    const Content data(f.root);
    CHECK(assets::rail_spec(data,cars/"coach.ovh"));
    CHECK(!assets::rail_spec(data,cars/"offset.ovh"));
    const auto component=assets::rail_component(data,cars/"offset.ovh");
    CHECK(component && component->visual && component->spec.reversed);
    CHECK(component->spec.front==-30 && component->spec.back==-6 && component->spec.bogie==1.2f);
    CHECK(component->spec.couple_back==cars/"coach.ovh");
    for(const auto& bad:{"missing.ovh","duplicate.ovh","long.ovh"})
        CHECK(!assets::rail_component(data,cars/bad));
}

void calendar() {
    using namespace std::chrono;
    using navigation::runs_on;
    using navigation::service_time;
    const sys_days monday=year{1992}/June/1;
    CHECK(runs_on(799,monday,false,false));
    CHECK(!runs_on(799,monday+days{5},false,false));
    CHECK(runs_on(800,monday+days{5},false,false));
    CHECK(runs_on(960,monday+days{6},false,false));
    CHECK(runs_on(960,monday,true,false));
    CHECK(!runs_on(799,monday,true,false));
    CHECK(runs_on(799,monday,false,true));
    CHECK(!runs_on(287,monday,false,true));
    CHECK(runs_on(287,monday,false,false));
    Fixture fixture;
    const auto file=fixture.map/"Holidays.txt";
    write(file,"[holiday]\n19920601\n[holidays]\n19920531\n19920603\n");
    navigation::Calendar calendar;
    calendar.load(file);
    CHECK(calendar.holiday(monday) && !calendar.holiday(monday+days{1}));
    CHECK(calendar.vacation(monday-days{1}) && calendar.vacation(monday+days{2}));
    CHECK(!calendar.vacation(monday+days{3}) && !calendar.vacation(monday-days{2}));
    CHECK(calendar.valid(640,monday) && !calendar.valid(384,monday));
    write(file,"[holiday]\n19920230\n");
    bool bad_date=false;
    try { calendar.load(file); } catch(const std::runtime_error&) { bad_date=true; }
    CHECK(bad_date && calendar.holiday(monday));
    calendar.load({});
    CHECK(!calendar.holiday(monday) && !calendar.vacation(monday));
    const auto last=service_time(30,86340,86640);
    CHECK(last && last->day==-1 && last->elapsed==90);
    const auto overnight=service_time(86430,86340,86640);
    CHECK(overnight && overnight->day==0 && overnight->elapsed==90);
    const auto next=service_time(86399,0,100);
    CHECK(next && next->day==1 && next->elapsed==-1);
    CHECK(!service_time(300,86340,86640));
    CHECK(!service_time(500,300,200));
    const auto delayed=navigation::CallWindow::at(125,110,6);
    CHECK(delayed.departure==131);
    const auto passing=delayed.next(20,170,0);
    CHECK(passing.arrival==151 && passing.departure==151);
    const auto recovered=passing.next(30,190,6);
    CHECK(recovered.arrival==181 && recovered.departure==190);
    const auto later=navigation::CallWindow::at(86448,86432,6);
    const auto shared=later.transfer(86430,86451,6,true);
    const auto deadhead=later.transfer(86430,86451,6,false);
    CHECK(shared.arrival==86448 && shared.departure==86454);
    CHECK(deadhead.arrival==86454 && deadhead.departure==86460);
    const auto turnaround=later.transfer(86455,86470,6,true);
    CHECK(turnaround.arrival==86455 && turnaround.departure==86470);
    const navigation::StandWait stand{86340,86580};
    CHECK(stand.continuous(.03f,1.f) && !stand.continuous(.06f,1.f));
    CHECK(!stand.continuous(0.f,.999f));
    CHECK(stand.use_day(86360)==0 && stand.use_day(86460)==0);
    CHECK(stand.use_day(60)==1 && !stand.use_day(193));
    const navigation::StandWait early{0,110};
    CHECK(early.use_day(86430)==-1 && !early.use_day(86600));
    const navigation::StandWait extended{50,951};
    CHECK(!extended.continuous(0,1));
}

void timetable_layers() {
    using namespace std::chrono;
    Fixture fixture;
    const auto accented=platform::path("Mar\xc3\xa9.ttl");
    const auto trip_name=platform::path("Mar\xc3\xa9 trip.ttp");
    fs::copy_file(fixture.tt/"Outbound.ttp",fixture.tt/trip_name);
    write(fixture.tt/accented,"[userallowed]\n[newtour]\nTown\nTown buses\n31\n"
          "[addtrip]\nMar\xc3\xa9 trip\n0\n600\n");
    Content content(fixture.root);
    const auto layer=fixture.map/"Chrono/1-June";
    write(layer/"Chrono.cfg","[startdate]\n19920601\n[enddate]\n19920603\n[deactivate_lines]\n1\n9\n");
    write(layer/"TTData/10.ttl","[userallowed]\n[newtour]\nReplacement\nTown buses\n31\n"
                               "[addtrip]\nOutbound\n0\n600\n");
    write(layer/"TTData/Busstops.cfg","[busstop]\nNew West\n0\n42\n");
    navigation::Catalog active(content,fixture.map,year{1992}/June/1);
    const auto unicode=active.find("Mar\xc3\xa9.ttl");
    CHECK(unicode && active.at(*unicode,0,0).available &&
          active.timetable->file("Mar\xc3\xa9 trip.ttp")==fixture.tt/trip_name);
    auto index=active.find("10");
    CHECK(index && !active.find("9") && active.timetable->folders.size()==2);
    const auto& selected=active.at(*index,0,0);
    CHECK(selected.origin=="New West" && selected.destination=="East");
    CHECK(selected.drivable && selected.spawn==1 && selected.arrival==607*60);
    CHECK(active.timetable->file("Outbound.ttp")==fixture.tt/"Outbound.ttp");
    navigation::Catalog expired(content,fixture.map,year{1992}/June/4);
    CHECK(expired.find("9") && !expired.find("10"));
    CHECK(expired.at(*expired.find("9"),0,0).origin=="West");
}

void duty_search() {
    using namespace std::chrono;
    Fixture f;
    const Content content(f.root);
    app::Options o;
    o.map="Town";
    o.date=year{1992}/June/2;
    o.time=30;
    std::vector<std::string> warnings;
    const auto runs=app::find_duties(content,o,&warnings);
    CHECK(runs.size()==1 && !warnings.empty()); // broken unrelated departures remain diagnostics
    CHECK(app::next_duty_time(content,o)==3600);
    auto clock=o;
    clock.time=3600;
    CHECK(app::next_duty_time(content,clock)==86340);
    clock.time=86399;
    CHECK(app::next_duty_time(content,clock)==3600);
    const auto& d=runs.front();
    CHECK(d.service_day==year{1992}/June/1 && d.date==o.date && d.time==30);
    CHECK(d.id==1 && d.stop==1 && d.stop_id==43 && d.profile==1 && d.speed>0);
    CHECK(d.file=="9.TTL" && d.trip_name=="Outbound" && d.next_stop=="East");
    CHECK(d.pose.position.z>15 && d.pose.position.z<55 && d.pose.rotation[3]==1);
    CHECK(d.platforms.size()==2 && d.platforms[0].id==42 && d.platforms[1].arrival==1443*60);
    const auto encoded=d.state.serialize();
    const auto decoded=app::DutyState::parse(encoded);
    CHECK(encoded==decoded.serialize() && decoded.speed==d.speed && decoded.station==d.state.station);
    const auto rejects=[](auto attempt) {
        try {attempt();}
        catch(const std::exception&) {return true;}
        return false;
    };
    for(const auto& input:{encoded+" ",encoded+"junk",encoded+"\n",std::string(129,'x'),
                           std::string{"D1 1992-06-01 42 0 0 nan 0"},std::string{"D1 1992-06-01 42 0 -1 0 0"},
                           std::string{"D1 1992-06-01 42 0 0 13.5 0"},std::string{"D1 1992-02-30 42 0 0 0 0"}})
        CHECK(rejects([&]{(void)app::DutyState::parse(input);}));
    o.spawn=1;
    CHECK(rejects([&]{app::take_duty(content,o,d,0);}));
    CHECK(rejects([&]{app::take_duty(content,o,d,2);}));
    CHECK(o.spawn==1 && !o.duty);
    auto invalid=d;
    invalid.pose.position.z+=5;
    CHECK(rejects([&]{app::take_duty(content,o,invalid);}));
    invalid=d;
    invalid.state.station+=5;
    CHECK(rejects([&]{app::take_duty(content,o,invalid);}));
    invalid=d;
    ++invalid.time;
    CHECK(rejects([&]{app::take_duty(content,o,invalid);}));
    o.trip_count=2;
    CHECK(rejects([&]{app::take_duty(content,o,d);}));
    o.trip_count=1;
    auto moving=o;
    app::take_duty(content,moving,d);
    CHECK(!moving.spawn && moving.pose && moving.duty && moving.schedule=="9.TTL");
    CHECK(moving.time==30 && moving.stop==1 && moving.duty->serialize()==encoded);
    CHECK(!moving.selection.profile && Schedule::load(f.tt/moving.schedule,moving.selection).profile==from_utf8("Night"));
    auto future=o;
    future.manual=true;
    CHECK(rejects([&]{app::take_duty(content,future,d);}));
    CHECK(!future.duty);
    app::take_duty(content,future,d,1);
    CHECK(future.date==o.date && future.time==180 && future.stop==1);
    CHECK(future.manual && future.duty->speed==0 && future.pose->position.z>50 && future.pose->position.z<51);
    o.time=3600;
    const auto late=app::find_duties(content,o);
    CHECK(late.size()==1 && late.front().trip==2 && late.front().service_day==d.service_day);
    CHECK(!late.front().speed && late.front().stop==0 && late.front().boarding);
    auto first=o;
    first.manual=true;
    app::take_duty(content,first,late.front(),0);
    CHECK(first.time==o.time && !first.duty->speed && first.stop==0);
    o.time+=.02f;
    CHECK(app::find_duties(content,o).at(0).stop==1);
    o.time=30;
    write(f.map/"Holidays.txt","[holiday]\n19920601\n");
    CHECK(app::find_duties(content,o).empty() && rejects([&]{app::take_duty(content,o,d);}));
    CHECK(app::next_duty_time(content,o)==86340);
    write(f.map/"Holidays.txt","[holiday]\n19920601\n[holiday]\n19920602\n");
    CHECK(!app::next_duty_time(content,o));
    write(f.map/"Holidays.txt","");
    write(f.tt/"Outbound.ttp","[trip]\n\nEast\n9\n[station_typ2]\n42\n[station_typ2]\n43\n"
          "[profile]\nDay\n7\n[profile]\nNight\n5\n[profile_otherstopping]\n1\n2\n");
    CHECK(rejects([&]{app::take_duty(content,o,d);}));
    const auto changed=app::find_duties(content,o);
    CHECK(changed.size()==1 && changed.front().platforms.back().waypoint);
    CHECK(rejects([&]{app::take_duty(content,o,changed.front(),1);}));
}

void corner_clearance() {
    vehicle::Spec bus;
    bus.size={2.5f,3.5f,11.f};
    bus.centre={0,1.75f,0};
    bus.max_curvature=.11f;
    bus.pivot=-3.2f;
    vehicle::State state;
    state.speed=3;
    world::CollisionIndex index;
    auto forecast=[&](float steer,float trend=0.f) {
        return navigation::corner_clearance(index,nullptr,bus,state,steer,trend);
    };
    CHECK(forecast(.14f)==0);
    for(float side:{-1.f,1.f}) {
        const auto post=Mat4::translation({1.7f*side,2,8.5f});
        index.add_box(1,10,post,{.18f,4,.18f});
        const auto bias=forecast(.14f*side);
        CHECK(bias*side<0 && std::abs(bias)<=.36f);
        CHECK(forecast(0)==0 && forecast(0,.4f*side)*side<0);
        CHECK(forecast(-.14f*side)==0);
        state.speed=8;
        CHECK(forecast(.14f*side)==0);
        state.speed=-1;
        CHECK(forecast(.14f*side)==0);
        state.speed=3;
        // A second post blocks the escape. Do not turn into it.
        index.add_box(2,11,Mat4::translation({-1.3f*side,2,8.5f}),{.4f,4,.18f});
        CHECK(forecast(.14f*side)==0);
        index.remove(2);
        index.remove(1);
        index.add_box(1,10,post,{.18f,4,.18f},{},world::ContactKind::parked);
        CHECK(forecast(.14f*side)==0);
        index.remove(1);
    }
    index.add_box(1,20,Mat4::translation({1.7f,.06f,8.5f}),{.18f,.12f,.18f});
    index.add_box(1,21,Mat4::translation({1.7f,5,8.5f}),{.18f,.4f,.18f});
    CHECK(forecast(.14f)==0);
    index.add_box(1,22,Mat4::translation({0,2,8.5f}),{7,4,.18f});
    CHECK(forecast(.14f)==0);
}

void berth_approach() {
    app::Guide guide;
    guide.points={{0,0,0},{0,0,20},{0,0,30},{3,0,38},{3,0,42}};
    guide.distances={0,20,30,30+std::hypot(3.f,8.f),34+std::hypot(3.f,8.f)};
    const float stop=guide.distances.back();
    const auto distant=navigation::berth_aim(guide,0,stop,8);
    CHECK(distant.point.x==0 && distant.alignment==0);
    const auto approach=navigation::berth_aim(guide,stop-8,stop,8);
    CHECK(guide.sample(stop-8).x<2 && std::abs(approach.point.x-3)<.001f);
    CHECK(approach.alignment==1);
    CHECK(std::abs(approach.point.z-guide.sample(stop-8).z)<.001f);
    CHECK(navigation::berth_aligned(guide,stop,guide.sample(stop),{0,0,1}));
    CHECK(!navigation::berth_aligned(guide,stop,guide.sample(stop)+Point3{-3,0,0},{0,0,1}));
    app::Guide straight;
    straight.points={{0,0,0},{0,0,40}};
    straight.distances={0,40};
    const auto ordinary=navigation::berth_aim(straight,35,40,8);
    CHECK(ordinary.alignment==0 && ordinary.point.z==35);
}

void lane_change() {
    Fixture fixture;
    write(fixture.tt/"StnLinks.cfg","[stnlink]\n32\n42\n43\n1\n1\n0\n32\n0\n1\n"
          "[stnlink_entry]\n41\n0\n0\n40\n[stnlink_entry]\n41\n1\n0\n0\n");
    auto trip=fixture.tt/"Outbound.ttp";
    const auto schedule=Schedule::load(trip);
    app::Route route;
    route.prepare(schedule,trip);
    std::map<std::size_t,app::Region> tiles;
    for(int lane=0;lane<2;++lane) {
        auto& path=tiles[0].tile.paths.emplace_back();
        path.object_id=41;
        path.index=lane;
        path.spline=true;
        path.direction=1;
        for(int j=40;j>=0;--j) path.points.push_back({3.f*float(lane),0,float(j)});
    }
    route.bind(tiles,schedule);
    const auto& guide=route.guides[1];
    CHECK(guide.start==0 && guide.end && guide.references==2 && guide.lanes.size()==1);
    CHECK(guide.points.size()==41 && std::abs(guide.points[16].x-1.5f)<.001f);
    CHECK(guide.points.front().x==0 && guide.points.back().x==3);
    CHECK(std::abs(route.lines[1].back().x-3)<.005f);
    CHECK(route.lines[1].back().z<33 && route.lines[1].back().z>31);
    // A short station link must finish the lane change by its berth.
    route.links[1].along_start=28;
    route.links[1].along_end=30;
    const auto before=route.line_revision;
    route.bind(tiles,schedule);
    CHECK(route.line_revision!=before);
    CHECK(guide.end && guide.sample(*guide.end).x>2.9f);
    route.links[1].along_start=0;
    route.links[1].along_end=32;
    for(auto& p:tiles[0].tile.paths) p.spline=false;
    route.bind(tiles,schedule);
    CHECK(!guide.end && guide.largest_gap>39);
    auto legacy=schedule;
    legacy.tracks.emplace_back().stations.resize(2);
    route.bind(tiles,legacy);
    CHECK(guide.end && guide.references==2 && guide.sample(*guide.end).x>2.9f);
    tiles.clear();
    route.bind(tiles,schedule);
    CHECK(!guide.start && guide.points.empty() && route.lines[1].empty());
}

void legacy_track() {
    Fixture fixture;
    Content content(fixture.root);
    // A track can contain a preceding/departure path and use obsolete
    // cumulative distances. Retain the timing convention but use only
    // the station's local offset and ordered object slots for geometry.
    const auto file=fixture.tt/"Old.ttp";
    write(fixture.tt/"Old.ttl","[userallowed]\n[newtour]\nA\nTown buses\n31\n"
          "[addtrip]\nOld\n0\n10\n[addtrip]\nMissingLane\n0\n20\n");
    const auto station=[](std::string name) {
        return "[trip]\n"+name+"\nEast\n8\n"
               "[station]\n42\n1\nWest\n0\n-1.2\n18\n15\n20\n"
               "[station]\n43\n1\nEast\n0\n1.4\n50\n55\n10\n"
               "[profile]\nDay\n10\n";
    };
    write(file,station("First"));
    write(fixture.tt/"MissingLane.ttp",station("Bad"));
    const std::string prefix="[track_entry]\n40\n0\n0\n123\n10\n0\n";
    write(fixture.tt/"First.TTR",prefix+"[track_entry]\n41\n0\n0\n990\n60\n0\n");
    write(fixture.tt/"Bad.ttr",prefix+"[track_entry]\n41\n9\n0\n990\n60\n0\n");
    // Unrelated deleted records with signed ordinals and tiles must not
    // prevent a valid match on the whole map.
    write(fixture.tt/"StnLinks.cfg",
          "[stnlink]\n0\n45\n0\n0\n0\n0\n0\n-1\n-1\n"
          "[stnlink]\n0\n46\n47\n0\n0\n0\n0\n0\n0\n[stnlink_entry]\n77\n0\n-1\n5\n");
    const navigation::Catalog catalog(content,fixture.map);
    const auto line=catalog.find("Old");
    CHECK(line);
    const auto& first=catalog.at(*line,0,0);
    CHECK(first.drivable && first.spawn==1 && first.first_stop==42 && first.last_stop==43);
    CHECK(!catalog.at(*line,0,1).drivable); // same IDs, distinct track slots
    auto schedule=Schedule::load(file);
    CHECK(schedule.tracks.size()==1 && schedule.tracks[0].paths.size()==2);
    CHECK(schedule.tracks[0].stations[0].entry==1 && schedule.tracks[0].stations[0].along==15);
    CHECK(schedule.stops[0].distance==18 && schedule.stops[1].distance==50);
    CHECK(std::abs(schedule.stops[0].arrival-600.f*18.f/70.f)<.001f);
    app::Route route;
    route.prepare(schedule,file);
    CHECK(route.legs[1].size()==1 && route.legs[1][0].object==41 && route.legs[1][0].slot==0);
    CHECK(route.links[1].lateral_start==-1.2f && route.links[1].lateral_end==1.4f);
    const auto map=TerrainMap::load(fixture.map);
    world::Loader loader(content,fixture.map,map);
    std::map<std::size_t,app::Region> regions;
    regions[0].tile=loader.load(0);
    route.bind(regions,schedule);
    CHECK(route.guides[1].start==15 && route.guides[1].end==55);
    CHECK(route.stands[0].located && route.stands[1].located);
    schedule.tracks[0].stations[1].entry=40;
    route.prepare(schedule,file);
    CHECK(route.legs[1].empty());
}

void short_approach() {
    Fixture fixture;
    Content content(fixture.root);
    write(fixture.map/"global.cfg","[map]\n0\n0\nroad.map\n");
    const std::string road=
        "[version]\n14\n[terrain]\n"
        "[spline]\n0\nSplines\\road.sli\n41\n0\n0\n10\n0\n12\n0\n48\n0\n0\n0\n0\n0\n0\n0\n0\n\n"
        "[object]\n0\nScenery\\stop.sco\n42\n12\n15\n0\n0\n0\n0\n7\nWest\n2\n1\n\n25\n1\nA\n"
        "[object]\n0\nScenery\\stop.sco\n43\n12\n55\n0\n0\n0\n0\n7\nEast\n2\n1\n\n25\n1\nA\n";
    const std::string approach=
        "[spline]\n0\nSplines\\road.sli\n44\n0\n0\n10\n0\n0\n0\n12\n0\n0\n0\n0\n0\n0\n0\n0\n\n";
    const std::string branch=
        "[spline]\n0\nSplines\\road.sli\n45\n0\n0\n10.3\n0\n0\n0\n12\n0\n0\n0\n0\n0\n0\n0\n0\n\n";
    const auto query=[&] {
        const navigation::Catalog catalog(content,fixture.map);
        return catalog.at(*catalog.find("9"),0,0).platform_start;
    };
    write(fixture.tt/"StnLinks.cfg","[stnlink]\n40\n42\n43\n1\n1\n3\n43\n0\n0\n"
          "[stnlink_entry]\n41\n0\n0\n48\n");
    write(fixture.map/"road.map",road);
    CHECK(!query());
    write(fixture.map/"road.map",road+approach);
    const auto joined=query();
    CHECK(joined && length(joined->position-Point3{11,0,5.5f})<.01f);
    write(fixture.map/"road.map",road+approach+branch);
    CHECK(!query()); // Two spatially feasible incoming branches
    write(fixture.tt/"StnLinks.cfg","[stnlink]\n40\n42\n43\n1\n1\n3\n43\n1\n1\n"
          "[stnlink_entry]\n44\n0\n0\n12\n[stnlink_entry]\n41\n0\n0\n48\n");
    CHECK(query()); // Timetable explicitly names the first branch
}

void common_projection() {
    TerrainMap map;
    map.world_coordinates=true;
    const auto south=TerrainMap::world_tile_width(11270),north=TerrainMap::world_tile_width(11271);
    map.tiles={{100,11270,"A","terrain",south},{130,11270,"B","terrain",south},
               {130,11271,"C","terrain",north},{100,11271,"D","terrain",north},
               {250,11271,"Missing",{},north}};
    auto a=app::tile_origins(map,0),b=app::tile_origins(map,2);
    CHECK(length(a[0])==0 && length(b[2])==0);
    for(std::size_t i=0;i<4;++i) CHECK(length(a[i]-a[2]-b[i])<.002f);
    CHECK(std::abs(a[1].x-30*south)<.002f);
    CHECK(std::abs(a[2].z-south)<.002f);
    // Project around the midpoint of the available cells [100,131].
    CHECK(std::abs((a[2].x-a[1].x)-14.5f*(north-south))<.002f);
    CHECK(std::abs(a[3].x+15.5f*(north-south))<.002f);
    CHECK(std::abs(a[2].x-a[1].x)<.5f && std::abs(a[3].x)<.5f);
}

void platform_start() {
    Fixture fixture;
    Content content(fixture.root);
    auto query=[&] {
        navigation::Catalog catalog(content,fixture.map);
        return catalog.at(0,0,0);
    };
    CHECK(!query().platform_start); // an authored entry already fits
    write(fixture.map/"global.cfg","[map]\n0\n0\nroad.map\n[entrypoints]\n1\n"
          "0\n8\n0\n11\n0\n15\n0\n1\n0\n0\n0\nOpposite side\n");
    const auto wrong=query();
    CHECK(!wrong.drivable && wrong.spawn==0 && wrong.platform_start);
    write(fixture.map/"global.cfg","[map]\n0\n0\nroad.map\n");
    const auto sparse=query();
    CHECK(!sparse.spawn && !sparse.drivable && sparse.platform_start);
    const auto& pose=*sparse.platform_start;
    CHECK(pose.tile_x==0 && pose.tile_z==0);
    CHECK(length(pose.position-Point3{11,0,5.5f})<.01f);
    CHECK(length(Mat4::quaternion(pose.rotation).vector({0,0,1})-Point3{0,0,1})<.001f);
    // Stale longitudinal data can be projected onto this same lane.
    write(fixture.tt/"StnLinks.cfg","[stnlink]\n40\n42\n43\n1\n1\n50\n55\n0\n0\n"
                                   "[stnlink_entry]\n41\n0\n0\n60\n");
    const auto shifted=query();
    CHECK(shifted.platform_start && length(shifted.platform_start->position-pose.position)<.01f);
    for(int direction:{1,2}) {
        write(fixture.root/"Splines/road.sli","[path]\n0\n1\n0\n2.7\n"+std::to_string(direction)+"\n");
        CHECK(!query().platform_start); // wrong heading or ambiguous direction
    }
    write(fixture.root/"Splines/road.sli","[path]\n1\n1\n0\n2.7\n0\n");
    CHECK(!query().platform_start); // walking paths cannot supply bus starts
}

void joined_tour() {
    Fixture fixture;
    Content content(fixture.root);
    // A stand can be owned by a different tile from all of its lanes.
    write(fixture.map/"global.cfg","[map]\n0\n0\nroad.map\n[map]\n1\n0\nplatform.map\n");
    fs::copy_file(fixture.map/"road.map.terrain",fixture.map/"platform.map.terrain");
    write(fixture.map/"platform.map","[version]\n14\n[terrain]\n"
          "[object]\n0\nScenery\\stop.sco\n43\n-288\n55\n0\n0\n0\n0\n7\nEast\n2\n1\n\n25\n1\nA\n");
    write(fixture.map/"road.map",
        "[version]\n14\n[terrain]\n"
        "[spline]\n0\nSplines\\road.sli\n41\n0\n0\n10\n0\n0\n0\n150\n0\n0\n0\n0\n0\n0\n0\n0\n\n"
        "[object]\n0\nScenery\\stop.sco\n42\n12\n15\n0\n0\n0\n0\n7\nWest\n2\n1\n\n25\n1\nA\n"
        "[object]\n0\nScenery\\stop.sco\n44\n12\n95\n0\n0\n0\n0\n7\nHill\n2\n1\n\n25\n1\nA\n"
        "[object]\n0\nScenery\\stop.sco\n45\n12\n135\n0\n0\n0\n0\n7\nDepot\n2\n1\n\n25\n1\nA\n");
    write(fixture.tt/"Busstops.cfg",
          "[busstop]\nWest\n0\n42\n[busstop]\nEast\n1\n43\n[busstop]\nHill\n0\n44\n[busstop]\nDepot\n0\n45\n");
    write(fixture.tt/"StnLinks.cfg",
          "[stnlink]\n40\n42\n43\n1\n1\n15\n55\n0\n0\n[stnlink_entry]\n41\n0\n0\n150\n"
          "[stnlink]\n40\n43\n44\n1\n1\n55\n95\n0\n0\n[stnlink_entry]\n41\n0\n0\n150\n"
          "[stnlink]\n40\n44\n45\n1\n1\n95\n135\n0\n0\n[stnlink_entry]\n41\n0\n0\n150\n");
    write(fixture.tt/"Middle.ttp","[trip]\n\nHill\n10\n[station_typ2]\n43\n[station_typ2]\n44\n[profile]\nFirst\n5\n");
    write(fixture.tt/"Last.ttp","[trip]\n\nDepot\n11\n[station_typ2]\n44\n[station_typ2]\n45\n[profile]\nLast\n6\n");
    const auto file=fixture.tt/"Tour.ttl";
    const std::string first="[userallowed]\n[newtour]\nA\nTown buses\n31\n[addtrip]\nOutbound\n1\n1435\n";
    write(file,first+"[addtrip]\nMiddle\n0\n2\n[addtrip]\nLast\n0\n1448\n");
    app::Route route;
    const auto date=std::chrono::year{1992}/std::chrono::June/1;
    auto joined=route.join(content,file,{},3,date);
    CHECK(joined && joined->stops.size()==4 && route.services.size()==3);
    CHECK(joined->timetable && app::station_tiles(*joined->timetable).at(43)==1);
    CHECK(route.services[0].first==0 && route.services[0].last==1 && route.services[2].last==3);
    CHECK(route.services[1].first==1 && route.services[1].line==from_utf8("10"));
    CHECK(joined->stops[1].arrival==1439*60 && joined->stops[1].departure==1442*60);
    CHECK(joined->stops[2].arrival==1447*60 && joined->stops[2].departure==1448*60);
    CHECK(joined->stops[3].arrival==1454*60 && joined->stops[3].distance==120);
    app::Options saturday;
    saturday.map="Town";
    saturday.date=std::chrono::year{1992}/std::chrono::June/6;
    saturday.time=180;
    saturday.trip_count=2;
    const auto after_midnight=app::find_duties(content,saturday);
    const auto middle=std::find_if(after_midnight.begin(),after_midnight.end(),[](const auto& d) {
        return d.file=="Tour.ttl";
    });
    CHECK(middle!=after_midnight.end() && middle->trip==1);
    CHECK(middle->service_day==std::chrono::year{1992}/std::chrono::June/5);
    app::take_duty(content,saturday,*middle);
    CHECK(Schedule::load(file,saturday.selection).stops.front().departure==1442*60);
    CHECK(saturday.duty && saturday.duty->service_day==middle->service_day);
    ScheduleSelection select;
    select.start_seconds=300;
    joined=route.join(content,file,select,2,date);
    CHECK(joined->stops.front().departure==300 && joined->stops[1].departure==720);
    const std::string skip="[profile_otherstopping]\n0\n2\n[profile_otherstopping]\n1\n2\n";
    write(fixture.tt/"Outbound.ttp","[trip]\n\nEast\n9\n[station_typ2]\n42\n[station_typ2]\n43\n"
        "[profile]\nDay\n7\n[profile]\nNight\n4\n"+skip);
    write(fixture.tt/"Last.ttp","[trip]\n\nDepot\n11\n[station_typ2]\n44\n[station_typ2]\n45\n"
        "[profile]\nLast\n6\n"+skip);
    joined=route.join(content,file,{},3,date);
    route.prepare(*joined,file);
    CHECK(route.waypoint(0) && !route.waypoint_halt(0));
    CHECK(!route.waypoint(1) && !route.waypoint(2));
    CHECK(route.waypoint(3) && route.waypoint_halt(3) && !route.waypoint(4));
    CHECK(!route.services[1].starts_without_boarding && route.services[2].starts_without_boarding);
    write(fixture.tt/"Middle.ttp","[trip]\n\nHill\n10\n[station_typ2]\n43\n[station_typ2]\n44\n"
        "[profile]\nFirst\n5\n"+skip);
    joined=route.join(content,file,{},3,date);
    route.prepare(*joined,file);
    CHECK(route.waypoint_halt(1) && route.waypoint_halt(2));
    auto rejected=[&](const std::string& suffix) {
        write(file,first+suffix);
        try { (void)route.join(content,file,{},2,date); }
        catch(const std::runtime_error&) {return true;}
        return false;
    };
    write(file,first+"[addtrip]\nLast\n0\n1450\n");
    joined=route.join(content,file,{},2,date);
    CHECK(joined->stops.size()==4 && route.services[0].last==1 &&
          route.services[1].first==2 && route.services[1].last==3);
    CHECK(joined->stops[1].object_id==43 && joined->stops[2].object_id==44);
    route.prepare(*joined,file);
    CHECK(!route.legs[2].empty());
    // The same distinct stops must still reject an absent transfer link.
    write(fixture.tt/"StnLinks.cfg",
          "[stnlink]\n40\n42\n43\n1\n1\n15\n55\n0\n0\n[stnlink_entry]\n41\n0\n0\n150\n"
          "[stnlink]\n40\n44\n45\n1\n1\n95\n135\n0\n0\n[stnlink_entry]\n41\n0\n0\n150\n");
    CHECK(rejected("[addtrip]\nLast\n0\n1450\n"));
    // Legacy tracks contain the authored transfer lane even when there is no
    // independent station link. Keep distinct calls and use their offsets.
    Schedule legacy;
    legacy.stops.resize(4);
    for (std::size_t i=0;i<4;++i) legacy.stops[i].object_id=42+static_cast<unsigned>(i);
    legacy.tracks={
        LegacyTrack{0,{{41,0,0,150}},{{0,0,1,15},{0,1,1,55}}},
        LegacyTrack{2,{{41,0,0,150}},{{0,0,1,95},{0,0,1,135}}}
    };
    route.prepare(legacy,file);
    CHECK(route.legs[2].size()==1 && route.links[2].along_start==55 &&
          route.links[2].along_end==95 && route.links[2].length==40);
    CHECK(rejected("[addtrip]\nMiddle\n0\n1437\n")); // overlapping services
    CHECK(rejected("")); // no second trip
    const auto road=fixture.map/"road.map";
    write(road,read_text(road)+
          "[object]\n0\nScenery\\stop.sco\n46\n12\n53\n0\n0\n0\n0\n7\nNew East\n2\n1\n\n25\n1\nA\n");
    write(fixture.tt/"Overlap.ttr","[track_entry]\n41\n0\n0\n99\n150\n0\n");
    write(fixture.tt/"Arrival.ttp","[trip]\nOverlap\nEast\n9\n"
          "[station]\n42\n0\nWest\n0\n1\n15\n15\n0\n"
          "[station]\n43\n0\nEast\n1\n1\n55\n55\n0\n[profile]\nDay\n4\n");
    write(fixture.tt/"Departure.ttp","[trip]\nOverlap\nHill\n10\n"
          "[station]\n46\n0\nNew East\n0\n1\n53\n53\n0\n"
          "[station]\n44\n0\nHill\n0\n1\n95\n95\n0\n[profile]\nDay\n4\n");
    const auto overlap=fixture.tt/"Overlap.ttl";
    write(overlap,"[userallowed]\n[newtour]\nA\nTown buses\n31\n"
          "[addtrip]\nArrival\n0\n600\n[addtrip]\nDeparture\n0\n605\n");
    joined=route.join(content,overlap,{},2,date);
    CHECK(joined->stops.size()==3 && joined->stops[1].object_id==46 &&
          route.services[0].last==1 && route.services[1].first==1 &&
          joined->tracks.front().stations.back().along==53);
    write(fixture.map/"platform.map","[version]\n14\n[terrain]\n");
    CHECK(rejected("[addtrip]\nMiddle\n0\n2\n")); // no shared stand in geometry
    CHECK(!route.join(content,file,{},1,date) && route.services.empty());
}

void updated_junction() {
    Schedule schedule;
    schedule.stops.resize(3);
    for(unsigned i=0;i<3;++i) schedule.stops[i].object_id=10+i;
    std::map<std::size_t,app::Region> regions;
    auto& tile=regions[0].tile;
    for(unsigned i=0;i<3;++i) {
        auto& stop=tile.stops.emplace_back();
        stop.id=10+i;
        stop.position={1,0,i==0?1.f:i==1?21.f:36.f};
    }
    auto lane=[&](unsigned owner,int slot,float a,float b) {
        auto& path=tile.paths.emplace_back();
        path.object_id=owner;
        path.index=slot;
        path.points={{0,0,a},{0,0,b}};
    };
    lane(1,0,0,10);
    lane(2,0,10,17);
    lane(2,1,17,25);
    lane(2,2,25,30);
    lane(3,0,30,40);
    const auto bind=[&] {
        app::Route route;
        route.legs={{},{{1,0,0,10},{2,8,0,7},{2,9,0,0}},{{2,9,0,8},{2,10,0,5},{3,0,0,10}}};
        route.links={{},{20,0,0,1,4,0,2},{15,0,0,4,6,0,2}};
        route.guides.resize(3);
        route.lines.resize(3);
        route.stands.resize(3);
        route.bind(regions,schedule);
        return route;
    };
    const auto valid=bind();
    CHECK(valid.legs[1][1].slot==0 && valid.legs[1].back().slot==1);
    CHECK(valid.legs[2].front().slot==1 && valid.legs[2][1].slot==2);
    CHECK(valid.guides[1].end==21 && valid.guides[2].start==4);
    CHECK(length(valid.lines[1].back()-valid.lines[2].front())<.001f);
    tile.stops[1].heading=180;
    CHECK(!bind().guides[1].end);
    tile.stops[1].heading=0;
    tile.paths[2].kind=1;
    CHECK(!bind().guides[1].end);
    tile.paths[2].kind=0;
    lane(2,3,17,25);
    CHECK(!bind().guides[1].end); // ambiguous motor path
}

void recover_stale_track() {
    Schedule schedule;
    schedule.stops.resize(2);
    schedule.tracks.emplace_back().stations.resize(2);
    schedule.stops[0].object_id=101;
    schedule.stops[1].object_id=102;
    std::map<std::size_t,app::Region> regions;
    auto& tile=regions[0].tile;
    world::Stop start,end;
    start.id=101; start.position={0,0,2};
    end.id=102; end.position={0,0,28};
    tile.stops={start,end};
    const auto lane=[&](std::uint32_t id,float a,float b,float height=0) {
        world::Path path;
        path.object_id=id;
        path.points={{0,height,a},{0,height,b}};
        tile.paths.push_back(path);
    };
    lane(1,0,10); lane(2,10,20); lane(3,20,30);
    const auto bind=[&](std::vector<app::LegPath> entries) {
        app::Route route;
        route.legs={{},std::move(entries)};
        route.links={{},{26,0,0,2,8,0,route.legs[1].size()-1}};
        route.guides.resize(2); route.lines.resize(2); route.stands.resize(2);
        route.bind(regions,schedule);
        return route;
    };
    const std::vector<app::LegPath> stale{{1,0,0,10},{99,0,0,10},{3,0,0,10}};
    auto repaired=bind(stale);
    CHECK(repaired.legs[1][1].object==2 && repaired.guides[1].references==3);
    CHECK(repaired.guides[1].start==2 && repaired.guides[1].end==28);
    auto duplicate=bind({{1,0,0,10},{1,0,0,10},{2,0,0,10},{3,0,0,10}});
    CHECK(duplicate.guides[1].references==duplicate.legs[1].size() &&
          duplicate.guides[1].end==28);
    lane(6,2000,2005);
    tile.paths.back().kind=1; tile.paths.back().direction=2; // stray pedestrian path
    lane(7,15,20);
    const auto outlier=bind({{1,0,0,10},{6,0,0,5},{7,0,0,5},{3,0,0,10}});
    CHECK(outlier.legs[1].size()==3 && outlier.legs[1][1].object==2);
    CHECK(outlier.guides[1].end==28);
    lane(4,10,20,2); // a deck above the road cannot substitute the lane
    CHECK(bind(stale).legs[1][1].object==2);
    // The missing owner can also carry a shared passenger station.
    Schedule berth=schedule;
    berth.stops.insert(berth.stops.begin()+1,ScheduledStop{});
    berth.stops[1].object_id=103;
    berth.tracks.front().stations.resize(3);
    world::Stop middle;
    middle.id=103; middle.position={0,0,15};
    tile.stops.push_back(middle);
    app::Route restored;
    restored.legs={{},{{1,0,0,10},{99,0,0,10}},{{99,0,0,10},{3,0,0,10}}};
    restored.links={{},{13,0,0,2,5,0,1},{13,0,0,5,8,0,1}};
    restored.guides.resize(3); restored.lines.resize(3); restored.stands.resize(3);
    restored.bind(regions,berth);
    CHECK(restored.legs[1].back().object==2 && restored.legs[2].front().object==2);
    CHECK(restored.guides[1].end==15 && restored.guides[2].start==5);
    CHECK(length(restored.lines[1].back()-restored.lines[2].front())<.001f);
    lane(5,10,20);
    auto ambiguous=bind(stale);
    CHECK(ambiguous.legs[1][1].object==99 && !ambiguous.guides[1].end);
    CHECK(ambiguous.guides[1].failure.find("object 99")!=std::string::npos);
}

void test() {
    Fixture fixture;
    Content content(fixture.root);
    navigation::Catalog catalog(content,"maps/town/global.cfg");
    CHECK(catalog.lines.size()==2);
    CHECK(catalog.find("TTData\\9.ttl")==0);
    CHECK(catalog.find("9")==0 && catalog.find("dEpOt.TTL")==1);
    CHECK(!catalog.find("unknown"));
    const auto& line=catalog.lines[0];
    CHECK(line.user_allowed && !catalog.lines[1].user_allowed);
    CHECK(line.tours.size()==2 && line.tours[0].trips.size()==4);
    CHECK(line.tours[0].name=="A" && line.tours[0].group=="Town buses" && line.tours[0].days==31);
    const auto& trip=catalog.at(0,0,0);
    CHECK(trip.available && trip.drivable && trip.spawn==1);
    CHECK(std::abs(trip.spawn_distance-std::sqrt(170.f))<.01f);
    CHECK(trip.name=="Outbound" && trip.line=="9" && trip.origin=="West" && trip.destination=="East");
    CHECK(trip.stops==2 && trip.profile==1 && trip.first_stop==42 && trip.last_stop==43);
    CHECK(trip.departure==1439*60 && trip.arrival==1443*60);
    CHECK(trip.description.find("23:59")!=std::string::npos && trip.description.find("24:03")!=std::string::npos);
    CHECK(catalog.warnings.size()==3);
    CHECK(!catalog.at(0,0,1).available && !catalog.at(0,0,3).available && !catalog.at(1,0,0).available);
    CHECK(catalog.at(0,0,2).arrival==1504*60 && catalog.at(0,1,0).arrival==312*60);
    bool rejected=false;
    try { (void)catalog.at(0,0,4); } catch(const std::out_of_range&) { rejected=true; }
    CHECK(rejected);
    write(fixture.map/"road.map.terrain","invalid grid");
    navigation::Catalog missing_terrain(content,fixture.map);
    CHECK(missing_terrain.at(0,0,0).available);
    CHECK(!missing_terrain.at(0,0,0).spawn && !missing_terrain.at(0,0,0).drivable);
    CHECK(missing_terrain.warnings.size()==4);
}
}

int main() {
    try {
        export_vectors();
        test(); calendar(); berth_approach(); corner_clearance(); lane_change(); legacy_track(); timetable_layers(); updated_junction(); recover_stale_track();
        common_projection(); platform_start(); short_approach(); joined_tour(); rail_offsets(); duty_search(); scheduled_deadlock();
    }
    catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
