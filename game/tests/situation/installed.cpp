// Read-only local probe. Paths, counts and fields are checked in memory.
#include "situation/situation.hpp"
#include "omsi.hpp"
#include "service.hpp"

#include <iostream>
#include <stdexcept>

namespace {
void check(bool value, const char* label) {
    if (!value) throw std::runtime_error(label);
}
}

int main(int argc,char** argv) try {
    using namespace openbus;
    using namespace openbus::situation;
    if (argc != 2) throw std::runtime_error("Usage: situation-installed GAME");
    const Content content(argv[1]);
    const auto inventory = list(content);
    std::size_t saved=0, vehicles=0, timetables=0, weather=0, warnings=0, presets=0, resolved=0, depots=0;
    for (const auto& file:inventory) {
        const auto s = load(content,file,"ENG");
        check(!s.map.empty() && s.date.ok() && s.time>=0 && s.time<86400,"invalid date or map");
        if (key(file.filename().string())=="laststn.osn") ++saved;
        if (s.vehicle) {
            const auto& v = *s.vehicle;
            check(v.instruments.valid(),"invalid initial instruments");
            const auto forward = Mat4::quaternion(v.rotation).vector({0,0,1});
            check(std::abs(length(forward)-1)<.0001f && std::isfinite(length(v.position)),"invalid pose");
            ++vehicles;
            if (!v.hof_file.empty()) ++depots;
            if (v.timetable) {
                check(!v.timetable->line.empty() && !v.timetable->tour.empty(),"empty timetable");
                ++timetables;
                if (!v.timetable->file.empty()) ++resolved;
            }
        }
        if (s.weather) {
            ++weather;
            check(s.weather->rain>=0 && s.weather->rain<=1 && s.weather->effective_visibility>0,
                  "invalid weather");
        }
        for (const auto& warning:s.warnings) {
            ++warnings;
            std::cerr<<"warning "<<file.lexically_relative(content.root())<<" "<<warning<<'\n';
        }
    }
    const auto line=load(content,"Linie 5.osn","ENG");
    check(line.vehicle.has_value(),"missing saved Line 5 bus");
    const auto& panel=line.vehicle->instruments;
    check(panel.odometer_km==152207.886 && panel.parking_lights && panel.battery_only &&
          panel.fuel_litres && std::abs(*panel.fuel_litres-111)<.01f && panel.ibis_target_only==231 &&
          panel.rain && panel.rain->front==1 && panel.rain->normal==1 && panel.rain->wiped==1,
          "Line 5 cab readings");
    check(line.name=="Line 5" && line.vehicle && line.vehicle->number=="3342" &&
          line.vehicle->plate=="B-V 3342" && line.vehicle->tile_x==2394 && line.vehicle->tile_z==11287 &&
          line.date==std::chrono::year{1986}/std::chrono::September/29 && line.weather &&
          line.weather->precipitation==1 && line.weather->rate==132 &&
          line.vehicle->hof_file.filename()=="Spandau 86.hof" && line.vehicle->matrix_nr==" 5 " &&
          line.vehicle->matrix_terminus.find("NERVENKLINIK")!=std::string::npos &&
          line.vehicle->terminus_code==231,"Line 5");
    const auto articulated=load(content,"Nur für Fortgeschrittene.osn");
    check(articulated.vehicle && articulated.vehicle->tile_x==2393 && articulated.tile_x==2392 &&
          articulated.vehicle->timetable && articulated.vehicle->timetable->line=="137" &&
          articulated.vehicle->timetable->entry==11 && articulated.vehicle->timetable->next_stop==0 &&
          articulated.vehicle->timetable->tour_index==5 && articulated.vehicle->timetable->stops==31 &&
          articulated.vehicle->hof_file.filename()=="Spandau 94.hof" &&
          articulated.vehicle->matrix_terminus_l2=="HAHNEBERG" && articulated.vehicle->terminus_code==329,
          "articulated selection");
    const auto file=articulated.vehicle->timetable->file;
    check(file==content.require("maps/Berlin-Spandau/Chrono/1000_FPW_19910602/TTData/137.ttl"),
          "137 service layer");
    ScheduleSelection selected;
    selected.tour=5;
    selected.trip=11;
    selected.service_date=articulated.date;
    const auto service=Schedule::load(file,selected);
    check(service.stops.at(1).object_id==381305 && service.stops[1].name==u"Hahneberg" &&
          std::abs(service.stops[1].distance-19.7f)<.01f && service.target==u"Freudstr",
          "1994 renamed stop and base link");
    selected.service_date=std::chrono::year{1991}/std::chrono::June/2;
    check(Schedule::load(file,selected).stops.at(1).name==u"Bergstr","1991 stop name");
    for (const auto& entry:std::filesystem::directory_iterator(content.require("Weather"))) {
        if (key(entry.path().extension().string())!=".owt") continue;
        const auto w=load_weather(content,entry.path(),"ENG");
        check(!w.name.empty() && w.visibility>=w.effective_visibility,"weather profile");
        ++presets;
    }
    std::cout<<"situations="<<inventory.size()<<" laststn="<<saved<<" vehicles="<<vehicles
             <<" timetables="<<resolved<<"/"<<timetables<<" depots="<<depots
             <<" companions="<<weather<<" presets="<<presets
             <<" warnings="<<warnings<<'\n';
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
