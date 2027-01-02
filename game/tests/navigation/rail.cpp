#include "app/session.hpp"
#include "assets/rail.hpp"
#include "assets/rolling_stock.hpp"

#include <algorithm>
#include <iostream>
#include <set>
#include <stdexcept>

using namespace openbus;

namespace {
void check(bool condition,int line) {
    if(!condition) throw std::runtime_error("rail service assertion failed at line "+std::to_string(line));
}
#define CHECK(value) check(bool(value),__LINE__)

app::Options settings(const std::filesystem::path& root,unsigned spawn,float seconds) {
    app::Options o;
    o.root=root;
    o.headless=true;
    o.map=spawn==6?"Grundorf":"Berlin-Spandau";
    o.spawn=spawn;
    o.schedule="none";
    o.time=seconds;
    o.authored_train_lengths=true; // Verify pre-v17 stock and exact timetable observations.
    o.buses=o.cars=o.walkers=0;
    return o;
}

struct Stop {
    unsigned spawn,clock,count;
    int platform;
    const char* service;
    const char* name;
};

void seeded_lengths(const std::filesystem::path& root) {
    auto options=settings(root,6,18108);
    options.authored_train_lengths=false;
    app::Session session(options);
    auto size=[&](unsigned seed) {
        options.seed=seed;
        session.scheduled.start(session.content,session.selection,options,session.landscape,*session.bus,0);
        const auto& trains=session.scheduled.trains();
        CHECK(trains.size()==1);
        const auto n=trains.front().cars.size();
        CHECK(n>=4 && n<=16 && session.landscape.traffic.trains().size()==n);
        return n;
    };
    const auto first=size(1);
    std::set<std::size_t> lengths{first};
    for(unsigned seed=2;seed<=8;++seed) lengths.insert(size(seed));
    CHECK(lengths.size()>1 && size(1)==first);
}

void approaching_stock(const std::filesystem::path& root) {
    app::Options options;
    options.root=root;
    options.headless=true;
    options.map="Berlin-Spandau";
    options.cars=options.walkers=0;
    options.spawn=41; // U-Bhf. Ruhleben
    options.range=500;
    app::Session session(options);
    auto& timetable=session.scheduled;
    auto& traffic=session.landscape.traffic;
    const auto observer=session.state().position;
    CHECK(timetable.trains().empty() && traffic.trains().empty());
    const auto hints=timetable.approaching_rail(observer);
    CHECK(!hints.empty() && hints.size()<=24 && hints==timetable.approaching_rail(observer));
    CHECK(timetable.approaching_rail(observer+Point3{100000,0,0}).empty());
    CHECK(timetable.trains().empty() && traffic.trains().empty());
    for(unsigned i=0;i<300 && timetable.trains().empty();++i)
        session.step({});
    CHECK(!timetable.trains().empty() && !traffic.trains().empty());
    for(const auto& train:timetable.trains())
        CHECK(train.cars.size()>=4 && train.cars.size()<=16);
    for(const auto& car:timetable.trains().front().cars) {
        CHECK(std::ranges::contains(hints,app::RailModelFile{car.vehicle,false}));
        for(const auto& part:car.parts)
            CHECK(std::ranges::contains(hints,app::RailModelFile{part.vehicle,true}));
    }
}

void visit(const std::filesystem::path& root,const Stop& stop) {
    auto options=settings(root,stop.spawn,float(stop.clock)-28);
    app::Session session(options);
    CHECK(session.scheduled.warnings().empty());
    std::map<std::filesystem::path,assets::RailSpec> specs;
    std::map<std::uint32_t,Point3> previous;
    float max_step=0,max_gap=0;
    unsigned seen=0,moving=0,opened=0;
    bool approaching=false,occupied=false,clear=false,match=false;
    for(unsigned k=0;k<4200;++k) {
        const auto& traffic=session.landscape.traffic;
        const auto& footprints=traffic.trains();
        std::map<std::uint32_t,Point3> current;
        CHECK(traffic.buses().empty());
        std::size_t i=0;
        for(const auto& train:session.scheduled.trains()) {
            CHECK(train.speed>=0 && train.speed<45 && !train.cars.empty());
            CHECK(train.doors>=0 && train.doors<=1 && (train.doors==0 || train.stopped));
            CHECK(train.platform>=-1 && train.platform<=1);
            std::optional<Point3> trailing;
            for(std::size_t j=0;j<train.cars.size();++j) {
                const auto& car=train.cars[j];
                const auto& body=footprints.at(i++);
                CHECK(car.headlights==(j==0) && car.taillights==(j+1==train.cars.size()));
                CHECK(body.kind==3 && body.speed==train.speed && car.length==body.length);
                CHECK(std::abs(length(car.direction)-1)<.001f && car.transform.vector({0,1,0}).y>.9f);
                const auto orientation=dot(car.direction,car.transform.vector({0,0,1}));
                CHECK(std::abs(orientation-(car.reversed?-1.f:1.f))<.001f);
                CHECK(dot(body.transform.vector({0,0,1}),car.direction)>.999f);
                if(!specs.contains(car.vehicle)) {
                    const auto spec=assets::rail_spec(session.content,car.vehicle);
                    CHECK(spec);
                    specs.emplace(car.vehicle,*spec);
                }
                const auto& spec=specs.at(car.vehicle);
                CHECK(std::abs(car.length-(spec.front-spec.back))<.001f);
                const auto leading=car.transform.point({0,0,car.reversed?spec.back:spec.front});
                if(trailing) {
                    const float gap=length(leading-*trailing);
                    CHECK(gap<1);
                    max_gap=std::max(max_gap,gap);
                }
                trailing=car.transform.point({0,0,car.reversed?spec.front:spec.back});
                const auto p=car.transform.point({});
                CHECK(current.emplace(body.id,p).second);
                if(auto prior=previous.find(body.id);prior!=previous.end()) {
                    const auto d=length(p-prior->second);
                    CHECK(d<1);
                    max_step=std::max(max_step,d);
                }
            }
            if(train.service==stop.service && train.cars.size()==stop.count) {
                ++seen;
                moving+=train.speed>1;
                opened+=train.doors>.5f;
                if(k==1400) {
                    CHECK(train.stopped && train.doors>.99f && train.next_stop==stop.name);
                    CHECK(train.platform==stop.platform);
                    match=true;
                }
            }
        }
        CHECK(i==footprints.size());
        previous=std::move(current);
        if(stop.spawn==44) {
            const int rail=traffic.aspect(3215389,0),road=traffic.aspect(3215389,1);
            approaching|=road==9 && rail==0;
            if(rail==6) {
                CHECK(approaching && road>=0 && road<6);
                occupied=true;
            }
            if(occupied && rail==0 && road==6) clear=true;
        }
        session.step({});
    }
    CHECK(match && seen>100 && moving>100 && opened>100);
    if(stop.spawn==44) CHECK(approaching && occupied && clear);
    options.trains=0;
    session.scheduled.start(session.content,session.selection,options,session.landscape,*session.bus,0);
    CHECK(session.scheduled.trains().empty() && session.landscape.traffic.trains().empty());
    CHECK(session.scheduled.approaching_rail(session.state().position).empty());
    if(stop.spawn==44) CHECK(session.landscape.traffic.aspect(3215389,1)==6);
    std::cout<<"  entry="<<stop.spawn<<" clock="<<app::clock_string(float(stop.clock))
             <<" station="<<stop.name<<" cars="<<stop.count<<" side="<<stop.platform
             <<" visible_ticks="<<seen<<" moving_ticks="<<moving<<" open_ticks="<<opened
             <<" max_step_m="<<max_step<<" max_coupler_gap_m="<<max_gap<<std::endl;
}

void sweep(const std::filesystem::path& root,std::optional<TimetableData::Date> date={}) {
    auto options=settings(root,49,0);
    if(date) {options.date=*date; options.selection.service_date=date;}
    options.trains=16;
    options.range=1200;
    app::Session session(options);
    CHECK(session.scheduled.warnings().empty());
    std::set<std::uint32_t> seen;
    std::set<std::string> lines,groups;
    std::size_t peak=0;
    bool old_loco=false,new_loco=false;
    for(int second=0;second<86400;second+=20) {
        session.time(float(second));
        const auto& trains=session.scheduled.trains();
        peak=std::max(peak,trains.size());
        CHECK(trains.size()<=options.trains);
        for(const auto& train:trains) {
            seen.insert(train.id);
            lines.insert(train.service);
            groups.insert(train.group);
            CHECK(train.speed>=0 && train.speed<45 && !train.cars.empty());
            if(train.group.starts_with("Fernzug_")) {
                const auto name=key(train.cars.front().vehicle.filename().string());
                old_loco|=name.starts_with("br132");
                new_loco|=name.starts_with("br218");
            }
        }
    }
    CHECK(lines.contains("Gueter") && lines.contains("S5"));
    CHECK(groups.contains("GZ_kohle_voll") && groups.contains("GZ_kesselwagen") && peak>1);
    if(date) {
        CHECK(lines.contains("IC_IR") && !lines.contains("Interzonen"));
        const bool newer=int(date->year())>=1992;
        CHECK(old_loco!=newer && new_loco==newer);
    } else CHECK(lines.contains("Interzonen") && !lines.contains("IC_IR"));
    std::cout<<"  date="<<(date?app::date_string(*date):"base")<<" samples=4320 departures="<<seen.size()
             <<" groups="<<groups.size()<<" peak="<<peak<<std::endl;
}
void articulated(const std::filesystem::path& root,const std::string& map) {
    auto options=settings(root,37,90);
    options.map=map;
    options.trains=16;
    options.range=1000;
    app::Session session(options);
    CHECK(session.scheduled.warnings().empty());
    std::set<std::filesystem::path> loaded;
    const auto visual=[&](const auto& file) {
        if(!loaded.insert(file).second) return;
        assets::RailVisual stock(session.content,session.library,file,false);
        const auto sample=stock.sample({},1);
        CHECK(!sample.parts.empty() && !sample.substitute);
    };
    std::set<unsigned> door_sizes;
    std::map<std::uint32_t,std::vector<Point3>> previous;
    float max_step=0;
    unsigned moving=0;
    const auto check_trains=[&](bool continuous) {
        const auto& bodies=session.landscape.traffic.trains();
        std::map<std::uint32_t,std::vector<Point3>> current;
        std::size_t i=0;
        for(const auto& train:session.scheduled.trains()) {
            const auto n=unsigned(train.cars.size());
            const bool commuter=train.service=="S1" || train.service=="S1I";
            float metres=0;
            unsigned pieces=0;
            for(const auto& car:train.cars) {
                const auto& body=bodies.at(i++);
                CHECK(body.kind==3 && body.length==car.length && body.speed==train.speed);
                if(!commuter) continue;
                CHECK(car.length>17 && car.length<20 && car.parts.size()>=2);
                CHECK(length(body.transform.point({})-car.transform.point({}))<1);
                visual(car.vehicle);
                metres+=car.length;
                auto& positions=current[body.id];
                positions.push_back(car.transform.point({}));
                for(const auto& part:car.parts) {
                    CHECK(length(part.transform.point({})-positions[0])<10);
                    CHECK(part.transform.vector({0,1,0}).y>.9f);
                    CHECK(std::abs(dot(part.transform.vector({0,0,1}),car.direction))>.95f);
                    positions.push_back(part.transform.point({}));
                    visual(part.vehicle);
                    ++pieces;
                }
                const auto prior=previous.find(body.id);
                if(continuous && prior!=previous.end()) {
                    CHECK(prior->second.size()==positions.size());
                    for(std::size_t j=0;j<positions.size();++j) {
                        const float delta=length(positions[j]-prior->second[j]);
                        CHECK(delta<1);
                        max_step=std::max(max_step,delta);
                    }
                }
            }
            if(!commuter) continue;
            CHECK(n==4 || n==6 || n==8);
            CHECK(pieces==5*n/2);
            CHECK(std::abs(metres-(n==4?74.845f:n==6?111.775f:148.785f))<.002f);
            moving+=train.speed>1;
            if(train.doors>.5f) {
                CHECK(train.stopped && train.next_stop.starts_with("Zehlendorf"));
                door_sizes.insert(n);
            }
        }
        CHECK(i==bodies.size());
        previous=std::move(current);
    };
    for(unsigned i=0;i<3600;++i) {
        check_trains(true);
        session.step({});
    }
    for(float time:{130.f,18800.f,24570.f}) {
        session.time(time);
        check_trains(false);
    }
    CHECK(loaded.size()==14 && moving>0 && max_step>.05f);
    CHECK(door_sizes.contains(6) && door_sizes.contains(8));
    if(map=="BRT Berlin") CHECK(door_sizes.contains(4));
    std::cout<<map<<" assembled_models="<<loaded.size()<<" formation_sizes="<<door_sizes.size()
             <<" moving_samples="<<moving<<" max_component_step_m="<<max_step<<std::endl;
}
} // namespace

int main(int argc,char** argv) try {
    if(argc==3 && std::string_view(argv[2])=="--articulated") {
        articulated(argv[1],"BRT Berlin");
        articulated(argv[1],"X10 Berlin");
        return 0;
    }
    if(argc<2 || argc>3 || (argc==3 && std::string_view(argv[2])!="--sweep")) {
        std::cerr<<"usage: rail-verify GAME_DIRECTORY [--sweep|--articulated]\n";
        return 2;
    }
    seeded_lengths(argv[1]);
    approaching_stock(argv[1]);
    visit(argv[1],{6,18108,4,1,"RB","Grundorf"});
    visit(argv[1],{44,18076,10,-1,"RB","Falkensee"});
    visit(argv[1],{49,14616,6,-1,"S5","Spandau-Haupt"});
    visit(argv[1],{41,14755,8,-1,"U1","Ruhleben"});
    if(argc>2) {
        using namespace std::chrono;
        sweep(argv[1]);
        sweep(argv[1],year{1991}/June/3);
        sweep(argv[1],year{1992}/June/1);
    }
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
