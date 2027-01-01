#include "navigation/autodrive.hpp"
#include "navigation/catalog.hpp"

#include <algorithm>
#include <iostream>
#include <set>
#include <stdexcept>

using namespace openbus;

namespace {
void require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

struct Run {
    const char* line;
    std::size_t tour,trip;
    std::optional<std::size_t> spawn;
    std::size_t expected;
    float metres;
    unsigned trips=1;
    bool overnight=false;
    unsigned waypoints=0;
};

void drive(const std::filesystem::path& root,const navigation::Catalog& catalog,const Run& run,bool berlin,
           bool collisions,bool matched_clock,std::optional<TimetableData::Date> date,bool manual) {
    const auto [line,tour,trip,spawn,expected,metres,trips,overnight,waypoints]=run;
    const auto index=catalog.find(line);
    require(index && catalog.lines[*index].user_allowed,"unknown timetable");
    const auto& selected=catalog.at(*index,tour,trip);
    require(selected.available && (spawn ? selected.drivable && selected.spawn==spawn :
            !selected.drivable && selected.platform_start.has_value()),"entry match failed");
    std::size_t total=selected.stops;
    for(unsigned i=1;i<trips;++i) {
        const auto& prior=catalog.at(*index,tour,trip+i-1);
        const auto& next=catalog.at(*index,tour,trip+i);
        require(next.available && prior.last_stop==next.first_stop,"inconsistent transfer in catalog");
        total+=next.stops-1;
    }
    const auto& last=catalog.at(*index,tour,trip+trips-1);
    require(total==expected && selected.arrival>selected.departure,"catalog times or stops");
    app::Options options;
    options.root = root;
    options.headless = true;
    options.autodrive = true;
    options.collisions = collisions;
    if(manual) {
        options.manual=true;
        options.bus="Vehicles/CW_IVECOBUS_LOWENTRY_FAMILY/0_00_0_busId4.bus";
        options.hof="Vehicles/MAN_SD202/Grundorf.hof";
    }
    if(date) {
        options.date=*date;
        options.selection.service_date=date;
    }
    options.map = berlin ? "Berlin-Spandau" : "Grundorf";
    options.schedule = std::string(line)+".ttl";
    options.spawn = spawn;
    if(!spawn) options.pose=selected.platform_start;
    options.selection.tour = tour;
    options.selection.trip = trip;
    options.trip_count=trips;
    if(berlin || matched_clock || trips>1) options.time=std::fmod(selected.departure,86400.f);
    if(overnight) options.selection.start_seconds=options.time=23*3600+52*60;
    std::cout << "  " << line << " tour=" << tour << " trip=" << trip
              << " trips=" << trips << " spawn=" << (spawn?std::to_string(*spawn):"platform")
              << " " << selected.description << std::endl;
    app::Session session(options);
    navigation::Driver driver;
    require(session.state().manual==manual,"unexpected gearbox");
    const auto& route = session.route;
    require(route.stands.size()==expected && route.index==0,"unexpected stop sequence");
    const auto& scheduled=session.bus->host().schedule->stops;
    const auto* original_stops=scheduled.data();
    require(scheduled.front().object_id==selected.first_stop && scheduled.back().object_id==last.last_stop,
            "catalog and session use different platforms");
    const float shift=overnight?options.time-selected.departure:0;
    require(std::abs(last.arrival+shift-std::max(scheduled.back().arrival,scheduled.back().departure))<.05f,
            "session arrival differs from catalog");
    require(route.services.size()==(trips>1?trips:0),"unexpected through-service plan");
    require(std::count_if(scheduled.begin(),scheduled.end(),[](const auto& row){ return row.stopping==2; })
                ==waypoints,"unexpected number of pass-through points");
    for(unsigned i=1;i<trips;++i) {
        const auto& prior=route.services.at(i-1);
        const auto& next=route.services.at(i);
        const auto& shared=scheduled.at(next.first);
        require(prior.last==next.first && next.trip==trip+i &&
                shared.arrival==prior.arrival && shared.departure==next.departure,
                "terminal coalescing or timing error");
    }
    std::vector<bool> checked(expected);
    std::size_t doors=0, passes=0, red_ticks=0, count=0, merges=0, wait_ticks=0;
    unsigned located=0,guided=0,observed=0;
    unsigned up=0,down=0,idle_shutdown=0;
    int top=0;
    float minimum_rpm=1e6f,maximum_rpm=0;
    float largest_gap=0, farthest=0;
    // Keep the original 55 minute budget for ordinary Berlin runs. A
    // 49 minute scheduled trip can spend over 55 minutes in traffic.
    // Allow up to an hour for long services and fail on an actual
    // three-minute standstill without intervening tour layovers.
    const bool long_trip=berlin && trips==1 && selected.arrival-selected.departure>2700;
    const unsigned limit=(long_trip?180000u:berlin?165000u:trips>1?60000u:36000u)*trips;
    unsigned last_move=0;
    float metres_moved=0;
    for (unsigned frame=0; frame<limit && !route.complete; ++frame) {
        const auto previous = session.state().position;
        const auto previous_service=route.service;
        const auto previous_passengers=route.onboard;
        const auto leg = std::max<std::size_t>(1,route.index);
        const auto& guide = route.guides[leg];
        if (!checked[leg] && guide.start && guide.end) {
            require(guide.references==route.legs[leg].size(),"incomplete station link at "+std::to_string(leg));
            require(!guide.lanes.empty() && guide.references>=guide.lanes.size(),"invalid lane count");
            require(*guide.end>*guide.start,"unordered station distances");
            require(guide.largest_gap < (berlin ? .5f : .1f),
                    "lane discontinuity at leg "+std::to_string(leg)+" of "+std::to_string(guide.largest_gap)+" m");
            largest_gap=std::max(largest_gap,guide.largest_gap);
            const auto& line = route.lines[leg];
            require(line.size()>=2,"empty route polyline");
            require(length(line.front()-guide.sample(*guide.start))<0.001f &&
                    length(line.back()-guide.sample(*guide.end))<0.001f,"station clipping failed");
            count+=guide.references;
            merges+=guide.references-guide.lanes.size();
            checked[leg]=true;
        }
        const int previous_gear=session.state().manual_gear;
        const auto controls = driver.update(session,app::tick);
        require(std::abs(controls.steer)<=1 && controls.brake>=0 && controls.brake<=1 &&
                controls.throttle>=0 && controls.throttle<=1 &&
                controls.clutch>=0 && controls.clutch<=1,"invalid control input");
        if(manual && session.state().manual_gear!=previous_gear) {
            const auto gear=session.state().manual_gear;
            require(gear>=0 && gear<=6 && session.state().clutch>.8f &&
                    controls.clutch==1 && controls.throttle==0,"unsafe gear change");
            up+=previous_gear>0 && gear>previous_gear;
            down+=gear>0 && gear<previous_gear;
            top=std::max(top,gear);
        }
        const auto approach=route.road();
        session.step(controls);
        const auto& state = session.state();
        if(state.distance>metres_moved+1) { last_move=frame; metres_moved=state.distance; }
        if(trips==1 && frame-last_move>9000)
            throw std::runtime_error(driver.status()+" without progress at "+std::to_string(state.distance)+" m");
        const auto& road=route.road();
        ++observed;
        located+=road.located;
        guided+=road.guided;
        require((!road.guided || road.located) && road.located==(road.speed_limit>0) &&
                road.signal_distance>=-1 && road.signals_passed>=road.red_entries &&
                (road.signal_aspect<0 || (road.signal_index>=0 && road.signal_distance>=0)),
                "inconsistent road observation");
        if(road.red_entries)
            throw std::runtime_error("red entry at "+std::to_string(state.distance)+" m through signal "+
                                     std::to_string(approach.signal_object)+"/"+
                                     std::to_string(approach.signal_index));
        if(road.overspeed_events)
            throw std::runtime_error("speed warning at "+std::to_string(state.distance)+" m with "+
                                     std::to_string(state.speed*3.6f)+" km/h for a "+
                                     std::to_string(road.speed_limit*3.6f)+" km/h limit");
        if(trips>1) {
            require(scheduled.data()==original_stops && route.boarded==route.onboard+route.alighted,
                    "through-run lost its original stops or occupants");
            if(route.service!=previous_service) {
                const auto& next=route.services.at(route.service);
                require(route.service==previous_service+1 && route.index==next.first && route.at_stop &&
                        std::max(state.door_front,state.door_rear)>.4f &&
                        route.onboard==previous_passengers && state.engine_on &&
                        session.bus->host().schedule->target==next.target,
                        "transfer failed to preserve the running vehicle or change service");
            }
            if(route.layover>0) {
                ++wait_ticks;
                require(route.at_stop && !route.served && state.door_front>.25f,
                        "left early during the layover");
            }
            for(const auto& other:session.scheduled.buses())
                require(other.service!=line || other.tour!=tour || other.trip<trip || other.trip>=trip+trips,
                        "scheduled vehicle duplicated a player trip");
        }
        if(manual) {
            const bool secured=route.layover>3 && route.at_stop && state.parking_brake &&
                               state.manual_gear==0 && std::abs(state.speed)<.05f;
            require((state.engine_on || secured) && state.transmission_gear==state.manual_gear,
                    "manual engine stopped or selected ratio not engaged");
            if(!state.engine_on) ++idle_shutdown;
            if(!secured) minimum_rpm=std::min(minimum_rpm,state.rpm);
            maximum_rpm=std::max(maximum_rpm,state.rpm);
        }
        if(state.contact) throw std::runtime_error("unexpected collision at "+std::to_string(state.distance)+
                                                   " m with object "+std::to_string(state.contact->id));
        require(!state.surface_missing,"missing road contact");
        require(length(state.position-previous)<0.75f,"discontinuous bus motion at tick "+std::to_string(frame));
        if (driver.status()=="Traffic signal" && std::abs(state.speed)<0.1f) ++red_ticks;
        if (route.passed_count!=passes) {
            const auto point=doors+passes;
            require(route.passed_count==passes+1 && route.served_count==point+1 &&
                    route.waypoint(point) && state.door_front<.1f && state.door_rear<.1f &&
                    route.onboard==previous_passengers && (point==0 || route.waypoint_halt(point) ||
                    state.speed>.1f),"pass-through point opened doors, stopped or exchanged passengers");
            ++passes;
        } else if (route.served_count != doors+passes) {
            require(route.served_count==doors+passes+1 && !route.waypoint(route.index) &&
                    route.at_stop && state.door_front>0.45f,
                    "stop served without an open door at rest");
            require(route.distance<10,"stopped too far from marker");
            farthest=std::max(farthest,route.distance);
            ++doors;
        }
    }
    require(route.complete && route.served_count==expected && doors+passes==expected && passes==waypoints,
            driver.status()+" before completing trip "+std::to_string(trip)+" at stop "+std::to_string(route.index));
    require(std::all_of(checked.begin()+1,checked.end(),[](bool v){return v;}),"unverified path link");
    for (int i=0;i<100;++i) session.step(driver.update(session,app::tick));
    const auto& state = session.state();
    require(route.service+1==trips,"missed a service change");
    if(trips>1 && !berlin) require(wait_ticks>9000,"terminal layover skipped");
    if(overnight) {
        using namespace std::chrono;
        require(sys_days(state.date)==sys_days(options.date)+days{1} && state.time<3600,
                "overnight service did not cross midnight");
    }
    require(std::abs(state.distance-metres)<65,"unexpected driven distance");
    require(state.parking_brake && state.gear==vehicle::Gear::Neutral &&
            std::abs(state.speed)<0.05f && state.door_front<0.02f && state.door_rear<0.02f,
            "final parking state");
    require(route.onboard==0 && route.boarded==route.alighted,"passenger imbalance");
    require(session.resets==0 && session.bus->machine().unhandled.empty(),"unexpected reset or missing callback");
    require(session.scheduled.warnings().empty(),"scheduled traffic could not load a service path");
    require(!collisions || (session.landscape.collision.stats().boxes>0 && !session.contact_ticks),
            "collision verification needs loaded boxes and continuous clearance");
    require(red_ticks>0,"red light never observed");
    require(route.road().signals_passed>0 && guided*2>observed,"road monitor did not follow the route");
    std::cout<<"  road_coverage="<<located<<"/"<<observed<<" guided="<<guided
             <<" signals="<<route.road().signals_passed<<" red_entries="<<route.road().red_entries
             <<" overspeed_s="<<route.road().overspeed_seconds<<std::endl;
    if(manual) {
        require(up && down && top>=3 && state.manual_gear==0,"manual gearbox not exercised");
        require(minimum_rpm>400 && maximum_rpm<2500,"unexpected engine speed");
        if(trips>1) require(idle_shutdown>100,"manual idle shutdown and restart not exercised");
        std::cout<<"  manual_up="<<up<<" down="<<down<<" top="<<top<<" idle_shutdown_ticks="<<idle_shutdown
                 <<" rpm_min="<<minimum_rpm<<" rpm_max="<<maximum_rpm<<'\n';
    }
    if(!berlin) require(merges==0 && count==(trips==3?142:trips==2?92:trip==0?50:42),
                        "unexpected Grundorf lane count");
    if(std::string_view(line)=="5 & 5N" && tour==0 && (trip==1 || trip==2))
        require(merges==(trips==2?8:trip==1?5:3) && count==(trips==2?683:trip==1?339:344),
                "line 5 lane change count");
    if(trips>1) std::cout<<"  transfers="<<route.service<<" layover_s="<<float(wait_ticks)*app::tick<<'\n';
    std::cout << "  trip=" << trip << " served=" << route.served_count << " calls=" << doors
              << " waypoints=" << passes << " paths=" << count << " merged=" << merges
              << " max_gap_m=" << largest_gap << " marker_distance_max_m=" << farthest
              << " red_wait_s=" << float(red_ticks)*app::tick << " boarded=" << route.boarded
              << " distance_m=" << state.distance << " elapsed_s=" << state.elapsed << '\n';
}

void verify(const std::filesystem::path& root,bool berlin,bool collisions,std::initializer_list<Run> runs,
            std::optional<TimetableData::Date> date={},bool manual=false) {
    Content content(root);
    navigation::Catalog catalog(content,content.require("maps",berlin?"Berlin-Spandau":"Grundorf"),date);
    std::size_t users=0,tours=0,trips=0,available=0,drivable=0;
    for(const auto& line:catalog.lines) {
        users+=line.user_allowed;
        tours+=line.tours.size();
        for(const auto& tour:line.tours) for(const auto& trip:tour.trips) {
            ++trips;
            available+=trip.available;
            drivable+=line.user_allowed && trip.drivable;
        }
    }
    if(date) std::cout << "  date=" << app::date_string(*date);
    std::cout << "  lines=" << catalog.lines.size() << " user_lines=" << users << " tours=" << tours
              << " departures=" << trips << " available=" << available << " matched_user_trips=" << drivable
              << " warnings=" << catalog.warnings.size() << '\n';
    for(const auto& run:runs) {
        drive(root,catalog,run,berlin,collisions,false,date,manual);
        if(!berlin && collisions && run.trip==1) drive(root,catalog,run,berlin,true,true,date,manual);
    }
}

// Validate one representative transfer for each unique pair of patterns.
// The same geometry can occur on hundreds of distinct departures.
void handovers(const std::filesystem::path& root,const std::string& map,
               std::optional<TimetableData::Date> date={}) {
    Content content(root);
    navigation::Catalog catalog(content,content.require("maps",map),date);
    std::set<std::pair<std::string,std::string>> visited;
    std::size_t direct=0,disconnected=0;
    for(const auto& line:catalog.lines) if(line.user_allowed) {
        for(std::size_t t=0;t<line.tours.size();++t) {
            const auto& trips=line.tours[t].trips;
            for(std::size_t i=1;i<trips.size();++i) {
                const auto& a=trips[i-1];
                const auto& b=trips[i];
                if(!a.available || !b.available || a.stops<2 || b.stops<2) continue;
                if(a.last_stop!=b.first_stop) {
                    ++disconnected;
                    continue;
                }
                ++direct;
                if(!visited.emplace(a.name,b.name).second) continue;
                ScheduleSelection selection;
                selection.tour=t;
                selection.trip=i-1;
                selection.service_date=date;
                selection.timetable=catalog.timetable;
                app::Route route;
                try {
                    const auto merged=route.join(content,line.file,selection,2,
                        date.value_or(std::chrono::year{1992}/std::chrono::June/1));
                    require(merged && merged->stops.size()==a.stops+b.stops-1 &&
                            merged->stops[a.stops-1].object_id==a.last_stop,"incorrect shared terminal");
                } catch(const std::exception& e) {
                    throw std::runtime_error(line.name+" "+std::to_string(t)+"."+
                                             std::to_string(i-1)+" "+a.name+" -> "+b.name+" "+e.what());
                }
            }
        }
    }
    require(!visited.empty(),"no eligible handovers on "+map);
    std::cout<<"  map="<<map<<" date="<<(date?app::date_string(*date):"base")
             <<" tested_pairs="<<visited.size()<<" shared_terminals="<<direct
             <<" different_stands="<<disconnected<<std::endl;
}
} // namespace

int main(int argc,char** argv) {
    bool berlin=false,collisions=false,chrono=false,manual=false,tours=false,platform=false,survey=false,night=false;
    for(int i=2;i<argc;++i) {
        if(std::string_view(argv[i])=="--berlin") berlin=true;
        else if(std::string_view(argv[i])=="--collisions") collisions=true;
        else if(std::string_view(argv[i])=="--chrono") chrono=true;
        else if(std::string_view(argv[i])=="--manual") manual=true;
        else if(std::string_view(argv[i])=="--tours") tours=true;
        else if(std::string_view(argv[i])=="--platform") platform=true;
        else if(std::string_view(argv[i])=="--handovers") survey=true;
        else if(std::string_view(argv[i])=="--night") night=true;
        else return 2;
    }
    if (argc<2) {
        std::cerr << "usage: navigation-verify GAME_DIRECTORY [--berlin] [--chrono] [--manual] "
                     "[--tours] [--platform] [--handovers] [--night] [--collisions]\n";
        return 2;
    }
    try {
        if((!chrono && !manual && !tours && !platform && !survey && !night) || berlin)
            verify(argv[1],false,collisions,{{"76",0,0,0,8,1290},{"76",0,1,3,7,1286}});
        if(manual)
            verify(argv[1],false,collisions,{{"76",0,0,0,8,1278},{"76",0,1,3,7,1278}},{},true);
        if(berlin) verify(argv[1],true,collisions,{
            {"5 & 5N",0,1,41,30,10681},{"5 & 5N",0,2,32,32,10959},
            {"5E",7,1,2,12,3794},{"5E",7,5,50,12,3833},
            {"92",1,1,6,31,10184},{"92",0,1,47,31,10993},
            {"13N",0,2,3,18,7209}});
        if(chrono) {
            using namespace std::chrono;
            verify(argv[1],true,collisions,{
                {"92",0,2,3,39,15163,1,false,4},{"92",0,3,44,38,15551,1,false,4}},year{1991}/June/1);
            verify(argv[1],true,collisions,{
                {"130 & N30",0,1,32,32,10940},{"130 & N30",0,2,41,30,10661},
                {"137",0,5,3,39,15163,1,false,2},{"137",0,2,44,38,15551,1,false,2}},year{1991}/June/3);
        }
        if(platform) {
            using namespace std::chrono;
            verify(argv[1],true,collisions,{{"137",0,1,{},26,10042,1,false,2}},year{1991}/June/3);
        }
        if(night) {
            using namespace std::chrono;
            verify(argv[1],true,collisions,{
                {"13N",0,0,{},29,10780,2,false,8},{"13N",0,1,{},39,14824,2,false,1},
                {"5 & 5N",0,0,{},44,16460,2,false,14},{"5 & 5N",1,22,32,42,13568,2},
                {"5 & 5N",1,28,32,27,8580,2,false,6},{"92E",0,1,6,22,7417,2,false,7}});
            verify(argv[1],true,collisions,{
                {"130 & N30",5,4,32,42,13568,2},{"137",0,0,{},32,12434,2,false,8},
                {"130 & N30",0,0,{},55,19176,2,false,23}},year{1991}/June/3);
        }
        if(tours) {
            using namespace std::chrono;
            verify(argv[1],false,collisions,{
                {"76",0,0,0,14,2558,2},{"76",0,0,0,21,3826,3},{"76",0,0,0,14,2557,2,true}});
            if(manual) verify(argv[1],false,collisions,{{"76",0,0,0,21,3822,3}},{},true);
            verify(argv[1],true,collisions,{{"5 & 5N",0,1,41,61,21595,2}});
            verify(argv[1],true,collisions,{{"130 & N30",0,1,32,61,21613,2}},year{1991}/June/3);
        }
        if(survey) {
            handovers(argv[1],"Grundorf");
            handovers(argv[1],"Berlin-Spandau");
            handovers(argv[1],"Berlin-Spandau",std::chrono::year{1991}/std::chrono::June/3);
        }
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
