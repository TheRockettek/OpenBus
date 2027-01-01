#include "app/session.hpp"
#include "navigation/catalog.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>

using namespace openbus;
namespace {
void require(bool ok,int line) {
    if(!ok) throw std::runtime_error("native scheduled service assertion at line "+std::to_string(line));
}
#define CHECK(value) require(bool(value),__LINE__)

struct Observed {
    std::map<std::uint32_t,Point3> previous;
    std::set<std::uint32_t> seen;
    std::set<std::pair<std::uint32_t,std::size_t>> platforms;
    unsigned moving{},braking{},open{},peak{};
    float max_step{};
    void check(const app::Session& session) {
        auto& vehicles=session.scheduled.buses();
        auto& traffic=session.landscape.traffic;
        auto& bodies=traffic.buses();
        CHECK(bodies.size()==vehicles.size() && bodies.size()<=session.options.buses);
        peak=std::max(peak,static_cast<unsigned>(vehicles.size()));
        world::Agent player;
        player.transform=session.state().transform();
        player.length=session.bus->spec().size.z;
        player.width=session.bus->spec().size.x;
        std::map<std::uint32_t,Point3> current;
        for(std::size_t i=0;i<vehicles.size();++i) {
            auto& bus=vehicles[i];
            auto& footprint=bodies[i];
            CHECK(footprint.kind==2 && footprint.id==bus.id && footprint.speed==bus.speed);
            CHECK(!world::footprints_overlap(footprint,player));
            for(auto& car:traffic.agents()) CHECK(!world::footprints_overlap(footprint,car));
            for(std::size_t j=0;j<i;++j) CHECK(!world::footprints_overlap(footprint,bodies[j]));
            CHECK(!bus.service.empty() && !bus.trip_name.empty() && !bus.next_stop.empty());
            CHECK(std::isfinite(bus.delay) && bus.speed>=0 && bus.speed<=13.401f);
            CHECK(bus.doors>=0 && bus.doors<=1);
            CHECK(bus.doors==0 || (bus.stopped && bus.boarding && bus.speed==0));
            const auto p=bus.transform.point({});
            const auto f=bus.transform.vector({0,0,1});
            const auto up=bus.transform.vector({0,1,0});
            CHECK(std::isfinite(p.x+p.y+p.z) && std::abs(length(f)-1)<.001f && up.y>.8f);
            if(auto it=previous.find(bus.id);it!=previous.end()) {
                const auto d=p-it->second;
                const float distance=std::hypot(d.x,d.z);
                CHECK(distance<.30f);
                max_step=std::max(max_step,distance);
            }
            CHECK(current.emplace(bus.id,p).second);
            seen.insert(bus.id);
            moving+=bus.speed>1;
            braking+=bus.braking;
            if(bus.doors>.5f) { ++open; platforms.emplace(bus.id,bus.stop); }
        }
        previous=std::move(current);
    }
    void report() const {
        std::cout<<"  distinct="<<seen.size()<<" peak="<<peak<<" platforms="<<platforms.size()
                 <<" moving_ticks="<<moving<<" braking_ticks="<<braking
                 <<" open_ticks="<<open<<" max_step_m="<<max_step<<'\n';
    }
};

void run(const std::filesystem::path& root,bool berlin) {
    app::Options options;
    options.root=root;
    options.headless=true;
    options.map=berlin?"Berlin-Spandau":"Grundorf";
    options.schedule="none";
    options.spawn=berlin?36:3;
    options.time=berlin?730*60:247*60-8;
    options.range=berlin?500:1200;
    if(!berlin) { options.buses=1;options.cars=options.walkers=0; }
    app::Session session(options);
    CHECK(session.scheduled.warnings().empty());
    CHECK(!session.scheduled.buses().empty());
    if(!berlin) {
        const auto& first=session.scheduled.buses().front();
        CHECK(first.service=="76" && first.tour==0 && first.trip==0);
        CHECK(first.boarding && first.doors==1 && first.stop==0);
    }
    Observed observed;
    observed.check(session);
    for(int i=0;i<9000;++i) {
        session.step({});
        observed.check(session);
    }
    observed.report();
    CHECK(observed.moving && observed.open && observed.braking && observed.platforms.size()>=2);
    CHECK(session.scheduled.warnings().empty());
    if(berlin) {
        CHECK(observed.seen.size()>=3);
        session.time(86399);
        for(int i=0;i<100;++i) session.step({});
        CHECK(session.state().time<2 && session.state().date==std::chrono::year{1992}/std::chrono::June/2);
    } else {
        session.time(0);
        CHECK(session.scheduled.buses().empty() && session.landscape.traffic.buses().empty());
        session.time(247*60-8);
        CHECK(session.scheduled.buses().size()==1);
        options.schedule="76.ttl";
        options.selection.trip=0;
        auto selection=app::select(session.content,options);
        session.scheduled.start(session.content,selection,options,session.landscape,*session.bus,1);
        CHECK(session.scheduled.buses().empty());
        session.scheduled.release_duty();
        session.scheduled.release_duty();
        CHECK(session.scheduled.buses().empty());
        session.scheduled.step(.02f,session.landscape,*session.bus);
        CHECK(session.scheduled.buses().size()==1 && session.scheduled.buses().front().trip==0);
    }
    session.scheduled.start(session.content,session.selection,options,session.landscape,*session.bus,0);
    CHECK(session.scheduled.buses().empty() && session.landscape.traffic.buses().empty());
}

void withdrawal(const std::filesystem::path& root) {
    app::Options o;
    o.root=root;
    o.headless=true;
    o.map="Berlin-Spandau";
    o.spawn=36;
    o.time=730*60;
    o.schedule="none";
    o.buses=64;
    o.cars=o.walkers=o.trains=0;
    app::Session sim(o);
    auto& services=sim.scheduled;
    CHECK(services.buses().size()>2);
    const auto selected=services.buses().front();
    const auto same=[&](const auto& bus) {
        return bus.service==selected.service && bus.tour==selected.tour && bus.trip==selected.trip;
    };
    o.schedule=selected.service+".ttl";
    o.selection.tour=selected.tour;
    o.selection.trip=selected.trip;
    const auto selection=app::select(sim.content,o);
    services.start(sim.content,selection,o,sim.landscape,*sim.bus,o.buses);
    const auto prior=services.buses();
    CHECK(!prior.empty() && std::none_of(prior.begin(),prior.end(),same));
    services.release_duty();
    services.step(.02f,sim.landscape,*sim.bus);
    const auto& current=services.buses();
    const auto restored=std::find_if(current.begin(),current.end(),same);
    CHECK(restored!=current.end() && current.size()==prior.size()+1);
    for(const auto& bus:prior) {
        const auto old=std::find_if(current.begin(),current.end(),[&](const auto& after){
            return after.id==bus.id;
        });
        CHECK(old!=current.end() && old->id<restored->id && old->trip==bus.trip &&
              old->service==bus.service && old->tour==bus.tour);
        CHECK(length(old->transform.point({})-bus.transform.point({}))<.30f);
    }
}

void sweep(const std::filesystem::path& root,std::optional<TimetableData::Date> date={}) {
    app::Options options;
    options.root=root;
    options.headless=true;
    if(date) {
        options.date=*date;
        options.selection.service_date=date;
    }
    options.map="Berlin-Spandau";
    options.spawn=36;
    options.schedule="none";
    options.cars=options.walkers=0;
    options.buses=64;
    app::Session session(options);
    std::size_t peak=0,minute=0;
    std::set<std::string> patterns,services;
    std::set<std::uint32_t> runs;
    navigation::Catalog catalog(session.content,session.content.require("maps",options.map),date);
    std::map<std::pair<std::string,std::size_t>,Schedule> profiles;
    std::size_t passes=0,moving_passes=0;
    for(unsigned i=0;i<1440;++i) {
        session.time(static_cast<float>(i*60));
        const auto& buses=session.scheduled.buses();
        if(buses.size()>peak) {peak=buses.size();minute=i;}
        for(const auto& bus:buses) {
            patterns.insert(bus.trip_name);
            services.insert(bus.service);
            runs.insert(bus.id);
            const auto line=catalog.find(bus.service);
            CHECK(line);
            const auto& published=catalog.at(*line,bus.tour,bus.trip);
            CHECK(published.name==bus.trip_name);
            auto [item,fresh]=profiles.try_emplace({bus.trip_name,published.profile});
            if(fresh) {
                ScheduleSelection selection;
                selection.profile=published.profile;
                selection.timetable=catalog.timetable;
                item->second=Schedule::load(catalog.timetable->file(bus.trip_name+".ttp"),selection);
            }
            const auto& stop=item->second.stops.at(bus.stop);
            if(stop.stopping==2) {
                CHECK(!bus.boarding && bus.doors==0);
                ++passes;
                moving_passes+=bus.speed>1;
            }
        }
    }
    CHECK(session.scheduled.warnings().empty());
    CHECK(peak>=5 && patterns.size()>=20 && runs.size()>300);
    CHECK(passes>0 && moving_passes>0);
    const bool post_change=date && *date>=std::chrono::year{1991}/std::chrono::June/2;
    CHECK(services.contains("130 & N30")==post_change && services.contains("137")==post_change);
    CHECK(services.contains("5 & 5N")!=post_change && services.contains("92")!=post_change);
    if(date) std::cout<<"  date="<<app::date_string(*date);
    std::cout<<"  sweep_minutes=1440 patterns="<<patterns.size()<<" distinct="<<runs.size()
             <<" peak="<<peak<<" first_peak_minute="<<minute
             <<" waypoint_samples="<<passes<<" moving="<<moving_passes<<'\n';
}
}

int main(int argc,char** argv) {
    bool day=false,layers=false;
    for(int i=2;i<argc;++i) {
        if(std::string_view(argv[i])=="--sweep") day=true;
        else if(std::string_view(argv[i])=="--chrono") layers=true;
        else return 2;
    }
    if(argc<2) {
        std::cerr<<"usage: scheduled-verify GAME_DIRECTORY [--sweep] [--chrono]\n";
        return 2;
    }
    try {
        run(argv[1],false);
        run(argv[1],true);
        withdrawal(argv[1]);
        if(day) sweep(argv[1]);
        if(layers) {
            using namespace std::chrono;
            for(const auto date:{year{1986}/June/2,year{1991}/June/1,year{1991}/June/3,
                                 year{1992}/June/1,year{1994}/June/1})
                sweep(argv[1],date);
        }
    }
    catch(const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }
}
