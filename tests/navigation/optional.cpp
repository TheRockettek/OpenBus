#include "navigation/autodrive.hpp"
#include "navigation/catalog.hpp"

#include <algorithm>
#include <iostream>
#include <set>
#include <stdexcept>

using namespace openbus;
namespace fs=std::filesystem;

namespace {

void require(bool ok,const std::string& reason) {
    if(!ok) throw std::runtime_error(reason);
}

struct Trial {
    std::string_view map,line;
    unsigned tour,trip,stops;
    float metres;
};

constexpr Trial trials[]={
    {"Muenchen_DEMO_1,02","150",0,0,6,1711},
    {"Muenchen_DEMO_1,02","150",0,1,8,1956},
    {"Hamburg109","109",0,0,21,8239},
    {"Hamburg109","109",0,1,21,8403},
    {"HK West Kowloon","2",0,0,20,6539},
    {"HK West Kowloon","2",0,1,18,6499},
    {"London","12",0,0,24,7292},
    {"London","12",0,1,22,8175},
    {"Berlin 300","300 Montag-Freitag",2,1,13,4449},
    {"Berlin 300","300 Montag-Freitag",18,9,11,4290},
    {"Express 91.06","EXPRESS 91.06",0,2,15,13503},
    {"Hamburg109_2","688",0,1,15,5082},
    {"DBC_Map","124",0,1,18,4145},
    {"DBC_Map","124",0,2,19,4131},
    {"Project_Numazu","N41",0,0,9,2010},
    {"Yorkshire","17",0,0,20,7073},
    {"X10 Berlin","110",0,0,10,3074},
    {"BRT Berlin","110",0,0,10,3073},
};

// Read each multi-stop pattern once. Keep the lane and marker records
// between patterns, discarding geometry as soon as its tile is surveyed.
void survey(const Content& content,const fs::path& folder,const navigation::Catalog& catalog,bool verbose) {
    const auto map=TerrainMap::load(folder);
    world::Loader loader(content,folder,map);
    const auto origins=app::tile_origins(map,map.spawns.empty()?0:map.spawns.front().tile);
    const auto stops=app::station_tiles(*catalog.timetable);
    std::map<std::size_t,app::Region> areas;
    const auto load=[&](std::size_t i) {
        if(i>=map.tiles.size() || map.tiles[i].terrain.empty() || areas.contains(i)) return;
        auto tile=loader.load(i);
        auto& area=areas[i];
        area.origin=origins.at(i);
        area.tile.paths=std::move(tile.paths);
        area.tile.stops=std::move(tile.stops);
    };
    std::set<std::string> patterns;
    unsigned total=0,entries=0,platforms=0,missing=0,ready=0,legacy=0;
    std::size_t links=0,bound=0;
    for(const auto& line:catalog.lines) if(line.user_allowed)
        for(const auto& tour:line.tours) for(const auto& trip:tour.trips) {
            if(!trip.available || trip.stops<2 || !patterns.emplace(trip.name).second) continue;
            ++total;
            entries+=trip.drivable;
            platforms+=trip.platform_start.has_value();
            const auto file=catalog.timetable->file(trip.name+".ttp");
            ScheduleSelection selection;
            selection.profile=trip.profile;
            selection.timetable=catalog.timetable;
            const auto schedule=Schedule::load(file,selection);
            legacy+=!schedule.tracks.empty();
            app::Route route;
            route.prepare(schedule,file);
            for(const auto& track:schedule.tracks) for(const auto& mark:track.stations) load(mark.tile);
            for(const auto& stop:schedule.stops)
                if(auto i=stops.find(stop.object_id);i!=stops.end()) load(i->second);
            for(const auto& leg:route.legs) for(const auto& path:leg) load(path.tile);
            route.bind(areas,schedule);
            require(route.stands.size()==trip.stops && route.legs.size()==trip.stops &&
                    route.guides.size()==trip.stops,"inconsistent pattern size for "+trip.name);
            const bool all_stops=std::ranges::all_of(route.stands,[](const auto& s){return s.located;});
            missing+=!all_stops;
            float farthest=0;
            unsigned invalid=0;
            for(std::size_t i=1;i<route.legs.size();++i) {
                const auto& guide=route.guides[i];
                ++links;
                if(!guide.start || !guide.end || *guide.end<=*guide.start ||
                   guide.references!=route.legs[i].size()) {
                    ++invalid;
                    continue;
                }
                ++bound;
                if(all_stops) farthest=std::max({farthest,
                    length(route.stands[i-1].position-guide.sample(*guide.start)),
                    length(route.stands[i].position-guide.sample(*guide.end))});
            }
            const bool start=trip.drivable || trip.platform_start.has_value();
            const bool complete=start && all_stops && !invalid && farthest<10;
            ready+=complete;
            if(verbose && !complete)
                std::cout<<"  "<<trip.name<<" start="<<start<<" all_stops="<<all_stops
                         <<" invalid_links="<<invalid<<" farthest_m="<<farthest<<'\n';
        }
    std::cout<<folder.filename().string()<<" patterns="<<total<<" legacy="<<legacy
             <<" entries="<<entries<<" platforms="<<platforms<<" missing_stands="<<missing
             <<" complete="<<ready<<" links="<<bound<<"/"<<links<<" regions="<<areas.size()
             <<" catalog_warnings="<<catalog.warnings.size()<<std::endl;
    require(total && ready && links && bound,"no complete multi-stop pattern");
}

void drive(const Content& content,const navigation::Catalog& catalog,const Trial& trial,bool collisions) {
    const auto line=catalog.find(trial.line);
    require(line && catalog.lines[*line].user_allowed,"missing player line");
    const auto& trip=catalog.at(*line,trial.tour,trial.trip);
    require(trip.available && (trip.drivable || trip.platform_start) && trip.stops==trial.stops,
            "trip or start changed");
    app::Options options;
    options.root=content.root();
    options.headless=options.autodrive=true;
    options.collisions=collisions;
    options.map=trial.map;
    options.schedule=std::string(trial.line)+".ttl";
    options.pose=trip.platform_start;
    if(!options.pose) options.spawn=trip.spawn;
    options.time=std::fmod(trip.departure,86400.f);
    if(options.time<0) options.time+=86400.f;
    options.selection.tour=trial.tour;
    options.selection.trip=trial.trip;
    std::cout<<trial.map<<" "<<trial.line<<" tour="<<trial.tour<<" trip="<<trial.trip
             <<" start="<<(options.pose?"platform":std::to_string(*options.spawn))<<std::endl;
    app::Session session(options);
    const auto& route=session.route;
    require(route.stands.size()==trial.stops && route.index==0,"unexpected initial stand");
    navigation::Driver driver;
    unsigned served=0,passes=0;
    std::size_t guided=0;
    int last_move=0;
    float distance=0;
    while(!route.complete && session.frame<360000) {
        const auto previous=session.state().position;
        const auto command=driver.update(session,app::tick);
        // The explicit contact verifier exercises the controller with body
        // sweeps enabled, independently of the runtime AUTO bypass.
        session.step(command,!collisions);
        const auto& s=session.state();
        require(length(s.position-previous)<.75f,"discontinuous motion");
        require(!s.contact && !s.surface_missing,"impact or surface miss");
        guided+=route.road().guided;
        if(s.distance>distance+1) {last_move=session.frame;distance=s.distance;}
        if(session.frame-last_move>9000)
            throw std::runtime_error(driver.status()+" at row "+std::to_string(route.index)+
                                     " after "+std::to_string(s.distance)+" m");
        if(route.served_count==served) continue;
        require(route.served_count==served+1,"missed a timetable row");
        if(route.waypoint(served)) {
            ++passes;
            require(s.door_front<.1f && s.door_rear<.1f,"open doors at waypoint");
        } else require(route.at_stop && s.door_front>.45f && std::abs(s.speed)<.15f,
                       "passenger stop without halt or open door");
        ++served;
    }
    require(route.complete && served==trial.stops && passes==route.passed_count,
            "incomplete service");
    for(int i=0;i<100;++i) session.step(driver.update(session,app::tick),!collisions);
    const auto& s=session.state();
    std::cout<<"  rows="<<served<<" waypoints="<<passes<<" boarded="<<route.boarded
             <<" distance_m="<<s.distance<<" elapsed_s="<<s.elapsed<<" guided="<<guided
             <<" signals="<<route.road().signals_passed<<" red="<<route.road().red_entries
             <<" speed_warnings="<<route.road().overspeed_events
             <<" map_warnings="<<session.landscape.warnings.size()
             <<" scheduled_warnings="<<session.scheduled.warnings().size()<<std::endl;
    require(std::abs(s.distance-trial.metres)<65,"unexpected travel distance");
    require(!route.onboard && route.boarded==route.alighted,"passenger imbalance");
    require(s.gear==vehicle::Gear::Neutral && s.parking_brake && std::abs(s.speed)<.05f &&
            s.door_front<.05f && s.door_rear<.05f,"bus not secured");
    require(!session.resets && !session.missing_surface_ticks && !session.contact_ticks &&
            session.bus->machine().unhandled.empty(),"reset, contact loss or unhandled callback");
    require(guided>static_cast<unsigned>(session.frame)/2 && route.road().signals_passed &&
            !route.road().overspeed_events && !route.road().red_entries,"road observation failed");
}

} // namespace

int main(int argc,char** argv) {
    if(argc<2) {
        std::cerr<<"usage: optional-verify GAME_DIRECTORY [--drive] [--collisions] [--verbose] [MAP ...]\n";
        return 2;
    }
    try {
        Content content(argv[1]);
        bool driving=false,collisions=false,verbose=false;
        std::set<std::string> maps;
        for(int i=2;i<argc;++i) {
            std::string arg(argv[i]);
            if(arg=="--drive") driving=true;
            else if(arg=="--collisions") driving=collisions=true;
            else if(arg=="--verbose") verbose=true;
            else if(arg.starts_with("--")) throw std::invalid_argument("unknown option "+arg);
            else maps.insert(arg);
        }
        const bool requested=!maps.empty();
        if(!requested) for(const auto& trial:trials) maps.emplace(trial.map);
        unsigned checked=0,driven=0,failures=0;
        for(const auto& name:maps) {
            const auto folder=content.find("maps",name);
            if(folder.empty() && !requested) {std::cout<<"skip "<<name<<'\n';continue;}
            try {
                require(!folder.empty(),"map not installed");
                navigation::Catalog catalog(content,folder);
                survey(content,folder,catalog,verbose);
                ++checked;
                if(!driving) continue;
                bool listed=false;
                for(const auto& trial:trials) if(name==trial.map) {
                    listed=true;
                    try {drive(content,catalog,trial,collisions);++driven;}
                    catch(const std::exception& e) {
                        std::cerr<<name<<" "<<trial.line<<" "<<trial.tour<<'.'<<trial.trip
                                 <<" failed: "<<e.what()<<'\n';
                        ++failures;
                    }
                }
                require(listed,"no driving case for this map");
            } catch(const std::exception& e) {
                std::cerr<<name<<" failed: "<<e.what()<<'\n';
                ++failures;
            }
        }
        std::cout<<"maps="<<checked<<" driven="<<driven<<" failures="<<failures<<'\n';
        return failures ? 1 : checked ? 0 : 77;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
