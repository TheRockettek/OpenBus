#include "situation/situation.hpp"
#include "omsi.hpp"
#include "service.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
using namespace openbus;
namespace fs = std::filesystem;
using namespace openbus::situation;

struct Files {
    fs::path root;
    Files() {
        root = fs::temp_directory_path()/("omsi-situation-"+std::to_string(std::random_device{}()));
        if (!fs::create_directory(root)) throw std::runtime_error("temporary directory creation failed");
    }
    ~Files() {
        std::error_code ec;
        fs::remove_all(root,ec);
    }
    void write(const fs::path& name, std::string_view text, bool utf16 = false) const {
        fs::create_directories((root/name).parent_path());
        std::ofstream out(root/name,std::ios::binary);
        if (utf16) {
            out.write("\xff\xfe",2);
            for (auto v:from_utf8(text)) {
                out.put(static_cast<char>(v & 255));
                out.put(static_cast<char>(v >> 8));
            }
        } else out.write(text.data(),static_cast<std::streamsize>(text.size()));
        if (!out) throw std::runtime_error("fixture write failed");
    }
};

void check(bool valid, const char* message) {
    if (!valid) throw std::runtime_error(message);
}

template<class F>
void rejected(F&& run, std::string_view message) {
    try { run(); }
    catch (const std::exception& e) {
        if (std::string_view(e.what()).find(message) != std::string_view::npos) return;
        throw;
    }
    throw std::runtime_error("unexpected acceptance");
}

void synthetic() {
    using namespace std::chrono;
    const Files files;
    const std::string header = "[map]\nmaps\\Test\\GLOBAL.CFG\n[time]\n1992\n60\n23\n59\n12.375\n";
    const std::string vehicle = "[vehicle]\nvehicles\\test\\line.BUS\n14.25\n3.5\n-12.25\n"
                                "0\n.707\n0\n.707\n0\n.1\n.2\n14\n-3\n6000.15\nDepot\n";
    files.write("maps/Test/global.cfg","");
    files.write("Vehicles/Test/Line.bus","");
    files.write("Vehicles/Test/Depot.hof","[name]\nFormer depot\n");
    files.write("Vehicles/Test/Renamed.HOF","[name]\t\t\nDEPOT\t\tNotes\n");
    files.write("Vehicles/Test/Unreadable.hof","[name]\n");
    const std::string ttl =
        "[newtour]\nOther\nDepot\n127\n[newtour]\nRoute 9\nDepot\n127\n"
        "[addtrip]\nTransit\n0\n0\n[addtrip]\nTransit\n0\n10\n[addtrip]\nTransit\n0\n20\n"
        "[addtrip]\nTransit\n0\n30\n[addtrip]\nTransit\n0\n40\n";
    files.write("maps/Test/TTData/A.ttl",ttl);
    files.write("maps/Test/TTData/B.ttl",ttl+ttl);
    files.write("maps/Test/TTData/C.ttl","[newtour]\nRoute 9\nDepot\n127\n[addtrip]\nMissing\n0\n10\n");
    files.write("maps/Test/TTData/Transit.ttp",
        "[trip]\n\nEnd\nA\n[station_typ2]\n10\n[station_typ2]\n11\n[station_typ2]\n12\n[profile]\nPeak\n10\n");
    files.write("maps/Test/TTData/Busstops.cfg",
        "[busstop]\nStart\n1\n10\n[busstop]\nMiddle\n1\n11\n[busstop]\nEnd\n1\n12\n");
    files.write("maps/Test/TTData/StnLinks.cfg","[StnLink]\n20\n10\n11\n[StnLink]\n60\n11\n12\n");
    files.write("maps/Test/Chrono/010/Chrono.cfg","[startdate]\n19920229\n[enddate]\n19920229\n");
    files.write("maps/Test/Chrono/010/TTData/A.TTL",ttl);
    files.write("maps/Test/Chrono/010/TTData/Busstops.cfg","[busstop]\nFestival\n1\n11\n");
    files.write("maps/Test/Chrono/010/TTData/StnLinks.cfg","[StnLink]\n30\n10\n11\n");
    files.write("maps/Test/Chrono/020/Chrono.cfg","[startdate]\n19920301\n[deactivate_lines]\n1\nA\n");
    files.write("maps/Test/Chrono/030/Chrono.cfg","[deactivate_lines]\n1\nA\n");
    files.write("maps/Test/Chrono/040/Chrono.cfg","[startdate]\n19920302\n");
    files.write("maps/Test/Chrono/040/TTData/A.ttl",ttl);
    files.write("maps/Error/Chrono/010/Chrono.cfg","[startdate]\n19920230\n");
    files.write("Situations/Trip.osn",
        "[name]\nNachmittagsfahrt\n[description]\nKöln\n[time]\n[end]\n"+header+
        "[centerkachel]\n13\n-3\n[mapcam]\n110\n40\n431\n5\n-30\n24\n[TT_active]\n[actuWeather]\n"+
        vehicle+"[ismyVehicle]\n[vars]\n2\nfirst\n42\n\n\nIBIS_TerminusCode\n231.000005651988\n"
        "[stringvars]\n7\nNumber\n0100\nident\nAB 100\nkennzeichen\nignored\ntext\n[myvehicle]\n"
        "Matrix_Nr\n 5 \nMatrix_Terminus\n  DEPOT  @ STATION \nMatrix_TerminusL1\nLine 1\nMatrix_TerminusL2\nLine 2\n"
        "[settimetable]\nA\nRoute 9\n4\n2\n1\n-69\n"+
        vehicle+"[coupledwith]\n25\n[stringvars]\n0\nnumber\nTrailer\n[myvehicle]\n41\n[view]\n3\n",true);
    files.write("Situations/Trip_ENG.dsc","[name]\nAfternoon\n[description]\nMultiline\ntext\n[end]\n");
    files.write("Situations/Trip_FRA.dsc","[name]\nPartial\n[description]\nNo end\n");
    files.write("Situations/Trip.osn.owt",
        "[name]\nClouds\n[fog]\n5000\n0.75\n[wind]\n90\n12\n[temp]\n-5\n-7\n[press]\n1012\n"
        "[clouds]\nOvercast 1\n250\n[precip]\n2\n200\n0\n-2\n1\n[groundwet]\n2\n3\n4\n[snow]\n[snowOnRoad]\n");
    files.write("maps/Test/laststn.osn","[map]\nmaps\\Old\\global.cfg\n[time]\n1990\n1\n0\n0\n0\n[myvehicle]\n-1\n");
    files.write("Weather/Clear.owt","[name]\nSch\xf6n\n[clouds]\n-1\n0\n[fog]\n0\n1\n[precip]\n0\n231\n0\n-2\n0\n");
    files.write("Weather/Rain.owt","[precip]\n1\n125\n0\n-2\n0\n");
    files.write("Weather/Legacy.owt","[precip]\r\n0\r\n32\r\n\r\n[snow]\r\n");
    files.write("other/unrelated.osn","[map]\n../../outside/global.cfg\n[time]\n1992\n366\n23\n59\n59.9999\n");
    files.write("other/bad.osn",header+vehicle+"[vars]\n1\none\n1\n");
    files.write("other/no-map.osn","[time]\n1992\n1\n12\n0\n0\n");
    files.write("other/no-time.osn","[map]\nmaps\\Test\\global.cfg\n");
    files.write("other/badtime.osn","[map]\nabc\n[time]\n1993\n366\n0\n0\n0\n");
    files.write("other/badnumber.osn","[map]\nabc\n[time]\n1992\n4\n0\n0\nnan\n");
    files.write("other/badrotation.osn",header+"[vehicle]\nunknown.bus\n0\n0\n0\n0\n0\n0\n0\n");
    files.write("other/duplicate.osn",header+vehicle+"[ismyVehicle]\n"+vehicle+"[ismyVehicle]\n");
    auto parked=vehicle;
    parked.replace(parked.find(".1\n.2\n"),6,".001\n0\n");
    const std::string saved_panel=
        "[ismyVehicle]\n[vars]\n14\nengine_n\n0\nengine_on\n0\nbremse_feststell\n.99999998430675\n"
        "elec_busbar_main_sw\n1\nelec_busbar_main\n0.9\ncp_schluessel_rot\n.5\nlights_stand\n.81\n"
        "Rain_Window_Front_Wetness\n.75\nrain_window_norm_wetness\n1\nRain_Window_Wiped_Wetness\n.125\n"
        "IBIS_RouteIndex\n-.99999998430675\nIBIS_Route\n0\nIBIS_LinieKurs\n0\nIBIS_TerminusCode\n231\nengine_tank_content\n111\n";
    files.write("other/parked.osn",header+parked+saved_panel,true);
    files.write("other/moving.osn",header+vehicle+saved_panel);
    files.write("other/incomplete.osn",header+parked+"[ismyVehicle]\n[vars]\n8\n"
                "Rain_Window_Front_Wetness\n0\nRain_Window_Norm_Wetness\n-1\nRain_Window_Wiped_Wetness\n1.2\n"
                "IBIS_RouteIndex\n-1\nIBIS_TerminusCode\n231\nlights_stand\n1\nelec_busbar_main\n.9\n"
                "engine_tank_content\nnan\nengine_on\n0\n");
    files.write("other/partial.osn",header);
    files.write("other/partial.osn.owt","[wind]\n100\n");
    files.write("other/bad.owt","[precip]\n1\n256\n0\n0\n0\n");
    files.write("other/text.osn","[name]\nSample\n[description]\ndemo\n");
    files.write("other/missing.osn",header+"[vehicle]\nmissing.bus\n0\n0\n0\n0\n0\n0\n1\n"
                "0\n0\n0\n0\n0\n0\n\n[ismyvehicle]\n[stringvars]\n0\nkennzeichen\nFallback\n");
    const Content c(files.root);
    const auto inventory = list(c);
    check(inventory.size()==2 && std::is_sorted(inventory.begin(),inventory.end()),"OSN discovery");
    const auto s = load(c,"Trip.osn");
    const auto panel=load(c,"other/parked.osn").vehicle->instruments;
    check(panel.valid() && panel.odometer_km==6000.15 && panel.parking_lights && panel.battery_only &&
          panel.fuel_litres==111 && panel.ibis_target_only==231 && panel.rain && panel.rain->front==.75f &&
          panel.rain->normal==1 && panel.rain->wiped==.125f,"typed cab readings");
    const auto rolling=load(c,"other/moving.osn").vehicle->instruments;
    check(!rolling.battery_only && !rolling.fuel_litres && rolling.rain,"moving vehicle battery interlock");
    const auto incomplete=load(c,"other/incomplete.osn").vehicle->instruments;
    check(incomplete.valid() && !incomplete.rain && !incomplete.ibis_target_only &&
          !incomplete.battery_only && !incomplete.parking_lights && !incomplete.fuel_litres,
          "incomplete or out of range initial readings");
    check(s.map == c.require("maps/Test") && s.tile_x==13 && s.tile_z==-3,"map resolution and centre");
    check(s.time==86352.375f && s.date==year{1992}/February/29,"fractional time and leap year");
    check(s.name=="Nachmittagsfahrt" && s.description=="Köln\n[time]","UTF-16 and description bounds");
    check(s.map_camera && s.map_camera->z==431 && s.view==3 && s.live_weather && s.timetable_active &&
          s.warnings.empty(),"scene metadata");
    check(s.vehicle && s.vehicle_id==41,"selected marker independent of runtime ID");
    const auto& v = *s.vehicle;
    check(v.bus==c.require("Vehicles/Test/Line.bus") && v.number=="0100" && v.plate=="AB 100" &&
          v.hof=="Depot" && v.tile_x==14 && v.tile_z==-3,"selected vehicle identifiers");
    check(v.hof_file==c.require("Vehicles/Test/Renamed.HOF") && v.terminus_code==231 &&
          v.matrix_nr==" 5 " && v.matrix_terminus=="  DEPOT  @ STATION " &&
          v.matrix_terminus_l1=="Line 1" && v.matrix_terminus_l2=="Line 2","depot and sign identity");
    check(v.position.x==14.25f && v.position.y==3.5f && v.position.z==-12.25f && v.odometer==6000.15 &&
          Mat4::quaternion(v.rotation).vector({0,0,1}).x>.999f,"vehicle coordinates");
    const auto& tt = v.timetable.value();
    check(tt.line=="A" && tt.tour=="Route 9" && tt.entry==4 && tt.next_stop==2 && tt.stop_state==1 &&
          tt.start_day==-69,"timetable cursors");
    check(tt.file==c.require("maps/Test/Chrono/010/TTData/A.TTL") && tt.tour_index==1 && tt.stops==3,
          "saved timetable resolution");
    ScheduleSelection selection;
    selection.service_date=s.date;
    selection.tour=tt.tour_index;
    selection.trip=static_cast<std::size_t>(tt.entry);
    const auto trip=Schedule::load(tt.file,selection);
    check(trip.stops.at(1).name==u"Festival" && trip.stops[1].distance==30 && trip.stops[1].arrival==2600 &&
          trip.stops.at(2).distance==90 && trip.timetable->link_lists.size()==2 &&
          trip.timetable->folders.front()==tt.file.parent_path(),"mixed timetable stop and path lookup");
    selection.service_date.reset();
    check(Schedule::load(tt.file,selection).stops.at(1).name==u"Festival","undated explicit overlay");
    selection.service_date=s.date;
    rejected([&] {trip.timetable->file("../Transit.ttp");},"basename");
    rejected([&] {Schedule::load(c.require("maps/Test/TTData/A.ttl"),selection);},"inactive");
    rejected([&] {TimetableData::load(c.require("maps/Error"),s.date);},"invalid Chrono date");
    auto changed=s;
    auto& selected=*changed.vehicle->timetable;
    resolve_timetable(c,changed,year{1992}/February/28);
    check(selected.file==c.require("maps/Test/TTData/A.ttl") && changed.warnings.empty(),"base timetable");
    resolve_timetable(c,changed,year{1992}/March/1);
    check(selected.file.empty() && !selected.stops && !changed.warnings.empty(),"deactivated line");
    resolve_timetable(c,changed,year{1992}/March/2);
    check(selected.file==c.require("maps/Test/Chrono/040/TTData/A.ttl") && changed.warnings.empty(),
          "new layer restores a previously disabled line");
    selected.entry=999;
    resolve_timetable(c,changed,s.date);
    check(selected.file.empty() && !changed.warnings.empty(),"stale trip index");
    selected.entry=0;
    for (const auto* name:{"B","C","../Transit","Unknown"}) {
        selected.line=name;
        resolve_timetable(c,changed,s.date);
        check(selected.file.empty() && changed.warnings.size()==1,"ambiguous, missing or invalid line");
    }
    selected.line="A";
    selected.next_stop=3;
    resolve_timetable(c,changed,s.date);
    check(selected.file==tt.file && selected.next_stop==3 && changed.warnings.size()==1,"stale stop ignored");
    const auto& weather=s.weather.value();
    check(weather.snow && weather.snow_on_road && weather.precipitation==2 && weather.rate==200 &&
          weather.cloud==1 && weather.temperature==-5 && weather.precipitation_vector.y==-2 &&
          weather.ground_wetness==4 && weather.visibility==5000 && weather.effective_visibility==100,
          "snow sidecar");
    const auto english=load(c,s.source,"eng");
    check(english.name=="Afternoon" && english.description=="Multiline\ntext","localized description");
    const auto french=load(c,s.source,"FRA");
    check(french.name==s.name && french.description==s.description && french.warnings.size()==1,
          "incomplete optional translation preserves original");
    const auto last=load(c,"maps\\Test\\laststn.osn");
    check(last.map==s.map && !last.weather && !last.vehicle && last.warnings.size()==2,
          "laststn relocation and missing weather");
    const auto clear=load_weather(c,"clear.owt"), rain=load_weather(c,"Rain.owt");
    check(clear.name=="Schön" && clear.cloud==0 && clear.rain==0 && clear.visibility==100000,
          "legacy weather and dry precipitation");
    check(rain.rain>0 && rain.effective_visibility==800,"rain visibility");
    check(load_weather(c,"Legacy.owt").snow,"optional precipitation vector");
    const auto unrelated=load(c,"other/unrelated.osn");
    check(unrelated.map.empty() && unrelated.time<86400 && unrelated.date==year{1992}/December/31,
          "reference isolation and time rounding");
    const auto partial=load(c,"other/partial.osn");
    check(!partial.weather && !partial.warnings.empty(),"optional malformed weather");
    const auto missing=load(c,"other/missing.osn");
    check(missing.vehicle && missing.vehicle->bus.empty() && missing.vehicle->plate=="Fallback",
          "missing bus keeps marker metadata");
    rejected([&] {load(c,"other/bad.osn");},"truncated record");
    rejected([&] {load(c,"other/no-map.osn");},"missing required map or time");
    rejected([&] {load(c,"other/no-time.osn");},"missing required map or time");
    rejected([&] {load(c,"other/badtime.osn");},"out of range");
    rejected([&] {load(c,"other/badnumber.osn");},"numeric field");
    rejected([&] {load(c,"other/badrotation.osn");},"quaternion");
    rejected([&] {load(c,"other/duplicate.osn");},"ambiguous");
    const auto fleet=load(c,"other/duplicate.osn","",{{},true});
    check(fleet.vehicles.size()==2 && fleet.vehicles[0].player_marked && fleet.vehicles[1].player_marked &&
          !fleet.vehicle && !fleet.selected,"multi-bus listing");
    const auto second=load(c,"other/duplicate.osn","",{1,false});
    check(second.vehicle && second.selected==1 && second.vehicles.size()==2,"explicit vehicle");
    rejected([&] {load(c,"other/duplicate.osn","",{2,false});},"ordinal");
    rejected([&] {load(c,"other/text.osn");},"unterminated");
    rejected([&] {load(c,"Trip.osn","../");},"language code");
    rejected([&] {resolve_timetable(c,changed,year{1992}/March/32);},"service date");
    rejected([&] {load(c,"../outside.osn");},"missing or invalid");
    rejected([&] {load(c,"Weather/Clear.owt");},"missing or invalid");
    rejected([&] {load_weather(c,"other/bad.owt");},"out of range");
}
} // namespace

int main() try {
    synthetic();
    std::cout << "Native situation tests passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
