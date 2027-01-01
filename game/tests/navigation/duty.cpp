#include "app/session.hpp"
#include "navigation/autodrive.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <set>
#include <stdexcept>

using namespace openbus;
namespace {
using namespace std::chrono;

void require(bool value,int row) {
    if(!value) throw std::runtime_error("native duty assertion at line "+std::to_string(row));
}
#define CHECK(value) require(bool(value),__LINE__)

template<class Callback> bool rejected(Callback&& action) {
    try { action(); }
    catch(const std::exception&) { return true; }
    return false;
}

std::vector<app::Duty> find(const Content& content,const app::Options& o) {
    std::vector<std::string> warnings;
    auto duties=app::find_duties(content,o,&warnings);
    std::set<std::pair<std::string,std::size_t>> tours;
    std::set<std::uint32_t> ids;
    std::cout<<o.map<<" "<<app::date_string(o.date)<<" "<<app::clock_string(o.time)
             <<" candidates="<<duties.size()<<" warnings="<<warnings.size()<<'\n';
    for(const auto& error:warnings) std::cerr<<error<<'\n';
    CHECK(!duties.empty());
    for(const auto& d:duties) {
        CHECK(ids.insert(d.id).second && tours.emplace(d.file,d.tour).second);
        CHECK(d.id && d.date==o.date && d.time==o.time && d.service_day.ok());
        CHECK(d.stop<d.stops && d.stops==d.platforms.size() && d.stop_id==d.platforms[d.stop].id);
        CHECK(d.next_stop==d.platforms[d.stop].name && !d.trip_name.empty());
        const auto text=d.state.serialize();
        CHECK(app::DutyState::parse(text).serialize()==text);
        CHECK(d.speed>=0 && d.speed<=13.4f && d.speed==d.state.speed);
        CHECK(!d.boarding || !d.speed);
    }
    const auto& first=duties.front();
    std::cout<<"  first="<<first.id<<" "<<first.file<<" "<<first.tour<<" "<<first.trip<<" "
             <<first.stop<<"/"<<first.stops<<" "<<first.next_stop<<" speed="<<first.speed
             <<" service="<<app::date_string(first.service_day)<<'\n';
    return duties;
}

void no_clone(const app::Session& session,const app::Duty& d) {
    for(const auto& bus:session.scheduled.buses())
        CHECK(bus.service!=d.service || bus.tour!=d.tour);
}

void verify(const Content& content,app::Options o,const app::Duty& d,bool finish=false) {
    const auto before=d.pose;
    app::take_duty(content,o,d);
    CHECK(o.duty && o.pose && o.stop==d.stop && !o.spawn && !o.cold);
    CHECK(o.time==d.time && o.date==d.date && o.selection.trip==d.trip && o.selection.tour==d.tour);
    CHECK(o.schedule==d.file && o.duty->serialize()==d.state.serialize());
    CHECK(length(o.pose->position-before.position)<1.e-5f);
    o.duty=app::DutyState::parse(o.duty->serialize());
    app::Session sim(o);
    CHECK(sim.route.index==d.stop && sim.bus->host().next_stop==d.stop);
    CHECK(sim.bus->host().schedule && sim.bus->host().schedule->stops[d.stop].object_id==d.stop_id);
    CHECK(std::abs(sim.state().speed-d.speed)<.01f);
    CHECK(std::abs(sim.state().time-d.time)<.01f && sim.state().date==d.date);
    CHECK(std::abs(sim.state().position.x-d.pose.position.x)<.01f);
    CHECK(std::abs(sim.state().position.z-d.pose.position.z)<.01f);
    if(o.estimate_load) {
        const auto& calls=sim.selection.prior_calls;
        std::size_t prior=0;
        for(std::size_t j=0;j<d.stop;++j) {
            if(d.platforms[j].waypoint) continue;
            CHECK(prior<calls.size());
            CHECK(calls[prior].id==d.platforms[j].id && calls[prior].arrival==d.platforms[j].arrival);
            ++prior;
        }
        CHECK(calls.size()==prior);
        CHECK(sim.route.onboard==passengers::estimate_load(calls,o.seed,sim.route.capacity,
                                                             o.passenger_factor,sim.route.density));
    } else CHECK(sim.selection.prior_calls.empty() && sim.route.onboard==0);
    CHECK(sim.landscape.traffic.trailers().size()==sim.bus->trailers().size());
    if(o.bus.find("VHA32598")!=std::string::npos) CHECK(sim.bus->trailers().size()==2);
    else if(o.bus.find("AG280")!=std::string::npos || o.bus.find("GN92")!=std::string::npos)
        CHECK(sim.bus->trailers().size()==1);
    const auto& approach=sim.selection.vehicle.approach;
    if(d.speed>0) {
        CHECK(!approach.empty() && approach.size()<=161);
        CHECK(length(approach.back().point({})-d.transform.point({}))<.01f);
        for(std::size_t i=1;i<approach.size();++i) {
            const auto delta=approach[i].point({})-approach[i-1].point({});
            CHECK(length(delta)<1.51f && dot(delta,approach[i-1].vector({0,0,1}))>-.051f);
        }
    } else CHECK(approach.empty());
    auto changed=o;
    changed.pose->position.x+=1;
    CHECK(rejected([&]{app::validate_duty(content,changed,sim.selection,sim.landscape);}));
    no_clone(sim,d);
    if(finish) {
        navigation::Driver driver;
        for(unsigned i=0;i<60000 && !sim.route.complete;++i) {
            sim.step(driver.update(sim,.02f));
            if(i%50==0) no_clone(sim,d);
            if(o.collisions) CHECK(!sim.state().contact);
            for(const auto& tail:sim.landscape.traffic.trailers()) {
                for(const auto& agent:sim.landscape.traffic.agents())
                    CHECK(!world::footprints_overlap(tail,agent));
                for(const auto& actor:sim.landscape.traffic.buses())
                    CHECK(!world::footprints_overlap(tail,actor));
            }
        }
        std::cout<<"  completed="<<sim.route.complete<<" stops="<<sim.route.served_count
                 <<" driver="<<driver.status()<<'\n';
        CHECK(sim.route.complete);
        CHECK(sim.route.served_count+sim.route.passed_count+d.stop==sim.route.stands.size());
        CHECK(!sim.route.onboard && sim.route.boarded+sim.initial_load==sim.route.alighted);
    }
}

void grundorf(const Content& content,app::Options o,bool search) {
    CHECK(app::find_duties(content,o).empty());
    CHECK(app::next_duty_time(content,o)==727*60);
    o.time=727*60;
    const auto noon=find(content,o);
    CHECK(noon.front().boarding && noon.front().stop==0 && noon.front().speed==0);
    if(!search) verify(content,o,noon.front(),true);
    o.time=86399;
    CHECK(app::next_duty_time(content,o)==247*60);
    o.time=247*60-6;
    const auto initial=find(content,o);
    const auto& first=initial.front();
    CHECK(first.id==1 && first.stop==0 && first.boarding && first.tour==0 && first.trip==0);
    o.time=247*60+70;
    const auto runs=find(content,o);
    const auto& d=runs.front();
    CHECK(d.id==first.id && d.speed>0 && d.stop>0);
    auto future=o;
    future.manual=true;
    CHECK(rejected([&]{app::take_duty(content,future,d);}));
    app::take_duty(content,future,d,d.stop+1);
    CHECK(future.manual && future.duty->speed==0 && future.time>o.time && future.stop==d.stop+1);
    CHECK(future.duty->stop_id==d.platforms[d.stop+1].id);
    if(search) return;
    verify(content,o,d,true);
    auto loaded=o;
    loaded.estimate_load=true;
    loaded.map_demand=false;
    verify(content,loaded,d,true);
    o.trip_count=2;
    verify(content,o,d,true);
    o.schedule="none";
    o.trip_count=1;
    o.spawn=3;
    o.range=1200;
    o.time=247*60-6;
    app::Session observer(o);
    auto live=observer.scheduled.duties(observer.landscape,*observer.bus);
    CHECK(!live.empty() && live.front().id==observer.scheduled.buses().front().id);
    CHECK(live.front().boarding && live.front().speed==0);
    verify(content,o,live.front());
    for(unsigned i=0;i<1400;++i) observer.step({});
    live=observer.scheduled.duties(observer.landscape,*observer.bus);
    CHECK(!live.empty() && live.front().speed>0);
    verify(content,o,live.front());
    auto taken=o;
    app::take_duty(content,taken,live.front());
    const auto selection=app::select(content,taken);
    auto& traffic=observer.scheduled;
    traffic.start(content,selection,taken,observer.landscape,*observer.bus,1);
    CHECK(traffic.buses().empty());
    traffic.release_duty();
    traffic.step(.02f,observer.landscape,*observer.bus);
    CHECK(traffic.buses().size()==1 && traffic.buses().front().trip==live.front().trip);
}

void delayed(const Content& content,app::Options o,bool onward) {
    // Keep the player parked on the selected lane to delay the other bus.
    // For this streaming fixture the observer alone changes tile. The
    // service actor's progress is never written by the test.
    o.time=247*60+70;
    o.pose=app::find_duties(content,o).at(0).pose;
    o.time=247*60+40;
    o.range=1200;
    o.schedule="none";
    o.buses=1;
    app::Session sim(o);
    auto advance=[&](int count) {
        for(int i=0;i<count;++i) {
            sim.bus->set_time(sim.state().time+1);
            sim.scheduled.step(1,sim.landscape,*sim.bus);
        }
    };
    advance(onward?660:120);
    const auto& active=sim.scheduled.buses();
    CHECK(active.size()==1);
    const auto prior=active.front();
    CHECK(prior.stopped && prior.trip==0 && prior.delay>(onward?570:45));
    auto visible=std::move(sim.landscape.loaded);
    sim.landscape.loaded.clear();
    advance(onward?380:2);
    CHECK(active.empty() && sim.landscape.traffic.buses().empty());
    sim.landscape.loaded=std::move(visible);
    const auto observer=sim.landscape.spawn(onward?0:3);
    sim.bus->teleport(observer.position,observer.heading);
    app::step_traffic(sim.landscape.traffic,0,*sim.bus);
    advance(2);
    CHECK(active.size()==1);
    const auto resumed=active.front();
    std::cout<<"  carried delay="<<prior.delay<<" -> "<<resumed.delay<<" trip="<<resumed.trip
             <<" stop="<<resumed.stop<<'\n';
    if(onward) {
        CHECK(resumed.trip==1 && resumed.delay>60 && resumed.delay<prior.delay-300);
    } else {
        CHECK(resumed.trip==0 && resumed.stop==prior.stop && resumed.delay>prior.delay-5);
        CHECK(length(resumed.transform.point({})-prior.transform.point({}))<25);
    }
    const auto duty=sim.scheduled.duties(sim.landscape,*sim.bus).at(0);
    CHECK(duty.delay==resumed.delay);
    app::take_duty(content,o,duty);
    CHECK(o.stop==resumed.stop && o.time==sim.state().time);
    sim.scheduled.step(0,sim.landscape,*sim.bus);
    CHECK(active.size()==1 && active.front().delay==0);
    CHECK(length(active.front().transform.point({})-resumed.transform.point({}))>25);
}

void terminal(app::Options o,bool reserved) {
    // Tour 0 reaches Krankenhaus at 04:14. The return uses the same
    // platform and heading at 04:22. An assigned player run also using
    // that marker must prevent a long closed-door stand occupation.
    o.time=254*60-30;
    o.range=1200;
    o.spawn=0;
    o.schedule=reserved?"76.ttl":"none";
    if(reserved) o.selection.trip=2;
    o.buses=1;
    app::Session sim(o);
    const auto& active=sim.scheduled.buses();
    const auto& bodies=sim.landscape.traffic.buses();
    CHECK(active.size()==1 && active.front().trip==0);
    const auto id=active.front().id;
    bool arrived=false,closed=false,opening=false,away=false;
    Point3 stand;
    const auto advance=[&] {
        sim.bus->set_time(sim.state().time+.25f);
        sim.scheduled.step(.25f,sim.landscape,*sim.bus);
    };
    while(sim.state().time<262*60+3) {
        advance();
        if(reserved && sim.state().time>256*60) {
            CHECK(arrived && active.empty() && bodies.empty());
            return;
        }
        if(reserved && active.empty()) continue;
        CHECK(active.size()==1 && bodies.size()==1);
        const auto& bus=active.front();
        CHECK(bus.id==id && bodies.front().id==id);
        if(bus.trip==0) {
            if(bus.boarding && bus.doors>.5f) {
                arrived=true;
                stand=bus.transform.point({});
            }
            continue;
        }
        CHECK(arrived && bus.trip==1 && bus.stop<=1 && !reserved);
        if(!bus.stop) {
            CHECK(bus.stopped && bus.speed==0 && length(bus.transform.point({})-stand)<.1f);
            if(sim.state().time<262*60-12) {
                CHECK(!bus.boarding && bus.doors==0);
                if(!closed) CHECK(sim.scheduled.duties(sim.landscape,*sim.bus).empty());
                closed=true;
            } else if(bus.doors>.5f) {
                if(!opening) {
                    const auto live=sim.scheduled.duties(sim.landscape,*sim.bus);
                    CHECK(live.size()==1 && live.front().id==id && live.front().trip==1);
                }
                opening=true;
            }
        } else if(bus.speed>.1f) {
            CHECK(sim.state().time>=262*60 && !bus.boarding && bus.doors==0);
            away=true;
        }
    }
    CHECK(arrived && closed && opening && away);
}

void articulated(const Content& content,app::Options o) {
    o.time=247*60+70;
    o.collisions=true;
    o.cars=16;
    o.walkers=24;
    const auto rows=find(content,o);
    for(auto file:{"MAN_NL_NG/MAN_GN92_main.bus","VanHool_A120_AG280/VHAG280-1979_Main.bus",
                   "VanHool_A3xx/VHA32598_Main.bus"}) {
        o.bus=file;
        verify(content,o,rows.front(),true);
        // A heavier departure also changes platform exchange times.
        // At the next junction the oncoming queue can now meet the
        // player while the bus is already turning across its path.
        auto loaded=o;
        loaded.estimate_load=true;
        loaded.map_demand=false;
        verify(content,loaded,rows.front(),true);
    }
}

void berlin(const Content& content,app::Options o,bool search) {
    o.map="Berlin-Spandau";
    for(const auto date:{year{1986}/June/2,year{1992}/June/1}) {
        o.selection.service_date=o.date=date;
        o.time=730*60;
        const auto duties=find(content,o);
        CHECK(duties.size()>8);
        const auto moving=std::find_if(duties.begin(),duties.end(),[](const auto& d){
            return d.speed>1 && d.stop>1;
        });
        CHECK(moving!=duties.end());
        if(!search) verify(content,o,*moving);
        o.time=60;
        const auto night=find(content,o);
        const auto overnight=std::find_if(night.begin(),night.end(),[&](const auto& d) {
            return sys_days(d.service_day)<sys_days(d.date);
        });
        CHECK(overnight!=night.end());
        if(!search) verify(content,o,*overnight);
    }
}
} // namespace

int main(int argc,char** argv) {
    bool search=false,extended=false,trailers=false;
    if(argc<2) {
        std::cerr<<"usage: duty-verify GAME_DIRECTORY [--search] [--berlin] [--articulated]\n";
        return 2;
    }
    for(int i=2;i<argc;++i) {
        if(std::string_view(argv[i])=="--search") search=true;
        else if(std::string_view(argv[i])=="--berlin") extended=true;
        else if(std::string_view(argv[i])=="--articulated") trailers=true;
        else return 2;
    }
    try {
        const Content content(argv[1]);
        app::Options o;
        o.root=content.root();
        o.headless=true;
        o.cars=o.walkers=o.trains=0;
        grundorf(content,o,search);
        if(!search) {
            delayed(content,o,false); delayed(content,o,true);
            terminal(o,false); terminal(o,true);
        }
        if(extended) berlin(content,o,search);
        if(trailers && !search) articulated(content,o);
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
