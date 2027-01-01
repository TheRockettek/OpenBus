// Synthetic chronology regression tests. Passing a local installation path
// also runs a read-only survey of the supplied Grundorf and Berlin layers.
#include "world/world.hpp"
#include "service.hpp"
#include "data_reader.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <random>
#include <set>
#include <stdexcept>

namespace {
using namespace openbus;
using namespace std::chrono;
namespace fs = std::filesystem;

void check(bool success, const std::string& text) {
    if (!success) throw std::runtime_error(text);
}

struct Files {
    fs::path root = fs::temp_directory_path()/("omsi-chrono-"+std::to_string(std::random_device{}()));
    fs::path map = root/"maps/Sample";
    Files() {
        check(fs::create_directory(root),"could not create test root");
        write(map/"global.cfg","[map]\n0\n0\nroad.map\n");
        std::string terrain(4+61*61*4,'\0');
        terrain[0]=60;
        write(map/"road.map.terrain",terrain);
        write(root/"Signs/Stop.sco","[busstop]\n");
        write(root/"Signs/Post.sco","[fixed]\n[new_attachment]\nattach_trans\n0\n0\n1\n");
        write(root/"Signs/Plate.sco","[fixed]\n[petrolstation]\n");
        write(root/"Roads/One.sli","[path]\n0\n1\n0\n3\n0\n");
        write(root/"Roads/Two.sli","[path]\n0\n1\n0\n3\n0\n[path]\n0\n-1\n0\n3\n1\n");
        write(map/"road.map",
              "[version]\n14\n"
              "[spline]\n0\nRoads\\One.sli\n18\n0\n0\n20\n0\n0\n0\n30\n0\n0\n0\n0\n0\n0\n0\n0\n\n"
              "[spline]\n0\nRoads\\One.sli\n21\n0\n0\n50\n0\n0\n0\n30\n0\n0\n0\n0\n0\n0\n0\n0\n\n"
              "[rule]\n0\nspeedlimit\n50\n0\n[rule]\n0\ntrafficdensity\n1\n4\n"
              "[splineAttachement]\n0\nSigns\\Post.sco\n100\n0\n0\n0\n5\n0\n0\n0\n0\n0\n0\n0\n"
              "[splineAttachement]\n0\nSigns\\Post.sco\n101\n1\n0\n0\n5\n0\n0\n0\n0\n0\n0\n0\n"
              "[object]\n0\nSigns\\Post.sco\n102\n5\n10\n0\n0\n0\n0\n0\n"
              "[attachobj]\n0\nSigns\\Plate.sco\n103\n102\n0\n0\n0\n0\n0\n0\n"
              "[object]\n0\nSigns\\Stop.sco\n104\n5\n11\n0\n0\n0\n0\n2\nSchool\n8\n");
        // Deliberately create layers out of priority order.
        write(map/"Chrono/020/Chrono.cfg","[startdate]\n19920410\n[enddate]\n19920412\n[ticketpack]\nB.otp\n");
        write(map/"Chrono/020/Road.map",
              "[version]\n14\n[selobject]\n104\n[relabel]\n2\nDetour\n12\n"
              "[selobject]\n105\n[typ]\nSigns\\Stop.sco\n[relabel]\n1\nStation\n"
              "[selspline]\n21\n[rule]\n1\ntrafficdensity\n0\n0\n");
        write(map/"Chrono/010/Chrono.cfg",
              "[startdate]\n19920401\n[enddate]\n19920414\n[ticketpack]\nA.otp\n[moneysystem]\nMoney.cfg\n");
        write(map/"Chrono/010/ROAD.MAP",
              "[version]\n14\n[selspline]\n18\n[delete]\n[selspline]\n21\n[typ]\nRoads\\Two.sli\n"
              "[rule]\n0\nspeedlimit\n30\n0\n[kill_rule]\n0\ntrafficdensity\n1\n4\n"
              "[selobject]\n102\n[delete]\n[selobject]\n104\n[relabel]\n1\nStation Road\n"
              "[object]\n0\nSigns\\Plate.sco\n105\n10\n20\n0\n0\n0\n0\n0\n[spline_terrain_align]\n");
        write(map/"Chrono/030/Chrono.cfg","[startdate]\n19920601\n[enddate]\n19920615\n");
        write(map/"Chrono/030/road.map",
              "[version]\n14\n[selobject]\n104\n[selobject]\n12345\n[delete]\n[relabel]\n1\nIgnored\n");
        write(map/"Chrono/040/Chrono.cfg","[startdate]\n19920701\n");
        write(map/"Chrono/040/road.map","[version]\n14\n[selobject]\n104\n[typ]\nBad.txt\n");
        write(map/"Chrono/050/Chrono.cfg","[enddate]\n19920131\n");
        write(map/"Chrono/050/road.map","[version]\n14\n[selobject]\n104\n[relabel]\n1\nInitial\n");
    }
    ~Files() { std::error_code ec; fs::remove_all(root,ec); }
    static void write(const fs::path& file,std::string_view data) {
        fs::create_directories(file.parent_path());
        std::ofstream out(file,std::ios::binary);
        out.write(data.data(),static_cast<std::streamsize>(data.size()));
        check(bool(out),"fixture write failed");
    }
};

bool object(const world::Tile& tile,std::uint32_t id) {
    return std::any_of(tile.objects.begin(),tile.objects.end(),[&](const auto& entry){return entry.id==id;});
}
bool rule(const world::Tile& tile, std::uint32_t id, int index, std::string_view name, float value) {
    for (const auto& path:tile.paths) if (path.object_id==id && path.index==index)
        for (const auto& item:path.rules) if (item.type==name && item.group==0 && item.value==value) return true;
    return false;
}

void synthetic() {
    Files files;
    Content content(files.root);
    const auto map=TerrainMap::load(files.map);
    const auto at=[&](std::optional<year_month_day> date) {
        return world::Loader(content,files.map,map,date).load(0);
    };
    const auto service=[&](std::optional<year_month_day> date) {
        return world::Loader(content,files.map,map,date).service_tile(0);
    };
    const auto base=at({});
    const auto original=service({});
    check(original && original->objects.size()==base.objects.size() && original->objects[3].id==103 &&
          original->objects[3].petrolstation && original->objects[3].transform.m==base.objects[3].transform.m,
          "service scan keeps attachment transform");
    check(base.objects.size()==5 && base.paths.size()==2 && base.stops.at(0).name=="School" &&
          base.chrono_files.empty() && base.warnings.empty(),"unchanged base");
    check(at(year{1992}/January/31).stops.at(0).name=="Initial","end-only layer");
    for (const auto date:{year{1992}/April/1,year{1992}/April/14}) {
        const auto tile=at(date);
        const auto marked=service(date);
        check(marked && marked->objects.size()==tile.objects.size() && !object(*marked,103) &&
              marked->objects.back().id==105 && marked->objects.back().petrolstation,
              "service scan follows deletion and replacement");
        check(tile.warnings.empty() && tile.chrono_files.size()==1 && tile.splines.size()==1 &&
              tile.splines[0].id==21 && tile.objects.size()==3 && tile.paths.size()==2,
              "inclusive dates, removed segments and children");
        check(!object(tile,100) && object(tile,101) && !object(tile,102) && !object(tile,103) &&
              object(tile,105) && tile.objects.back().align_terrain && tile.splines.front().align_terrain==0 &&
              tile.objects.front().transform.point({}).x==50,
              "preserve attachment target after deletion");
        check(tile.stops.at(0).name=="Station Road" && tile.stops[0].boarding_max==10 &&
              tile.paths[0].rules.size()==1 && rule(tile,21,0,"speedlimit",30),
              "replace labels, remove and override rules");
    }
    const auto date=year{1992}/April/11;
    check(!service(date),"service scan omits tile on which all petrol stations were replaced");
    const auto calendar=active_chrono(files.map,date);
    check(calendar.size()==2 && calendar[0].money_system=="Money.cfg" && calendar[1].ticket_pack=="B.otp",
          "calendar order and economy metadata");
    const auto tile=at(date);
    check(tile.chrono_files.size()==2 && tile.stops.at(0).name=="Detour" && tile.stops[0].boarding_max==12 &&
          tile.stops.at(1).name=="Station" && rule(tile,21,1,"trafficdensity",0),
          "later changes refer to additions in an earlier layer");
    check(at(year{1992}/April/15).stops.at(0).name=="School","overlay expires");
    const auto stale=at(year{1992}/June/5);
    check(stale.warnings.size()==1 && stale.stops.at(0).name=="School","unknown selector clears current object");
    bool rejected=false;
    try { at(year{1992}/August/1); }
    catch (const std::runtime_error& e) { rejected=std::string_view(e.what()).find("invalid Chrono type")!=std::string_view::npos; }
    check(rejected,"unsupported replacement type");
}

void check_services(const fs::path& map, year_month_day date) {
    const auto view=std::make_shared<const TimetableData>(TimetableData::load(map,date));
    std::set<std::pair<std::string,std::size_t>> patterns;
    std::size_t entries=0;
    for (const auto& file:view->lines) {
        data::Reader line(file);
        std::string tag;
        while (line.tag(tag)) if (tag=="[addtrip]") {
            const auto name=line.text();
            patterns.emplace(name,line.integer());
            line.seconds();
            ++entries;
        }
    }
    for (const auto& [name,profile]:patterns) {
        ScheduleSelection selected;
        selected.timetable=view;
        selected.profile=profile;
        Schedule::load(view->file(name+".ttp"),selected);
    }
    check(!patterns.empty(),"no timetable patterns");
    std::cout<<map.filename().string()<<" "<<int(date.year())<<" lines="<<view->lines.size()
             <<" entries="<<entries<<" patterns="<<patterns.size()<<'\n';
}

void installed(const Content& content) {
    const auto grundorf=content.require("maps/Grundorf");
    const auto training=TerrainMap::load(grundorf);
    std::size_t index=0;
    while (index<training.tiles.size() && training.tiles[index].filename!="tile_1_1.map") ++index;
    const auto before=world::Loader(content,grundorf,training,year{1992}/March/31).load(index);
    const auto works=world::Loader(content,grundorf,training,year{1992}/April/1).load(index);
    check(works.chrono_files.size()==1 && object(works,8832) && !object(works,8968) &&
          !object(before,8832) && object(before,8968),"Grundorf barriers");
    check(rule(works,18,0,"trafficdensity",0) && rule(works,18,2,"speedlimit",30),"Grundorf closure");
    std::cout<<"Grundorf tile_1_1 before="<<before.objects.size()<<" during="<<works.objects.size()<<'\n';
    check_services(grundorf,year{1992}/April/1);
    const auto berlin=content.require("maps/Berlin-Spandau");
    const auto map=TerrainMap::load(berlin);
    std::set<fs::path> visited;
    std::set<std::string> warnings;
    check_services(berlin,year{1986}/September/29);
    for (const auto date:{year{1989}/April/15,year{1990}/January/1,year{1991}/June/2,year{1994}/July/7}) {
        check_services(berlin,date);
        world::Loader loader(content,berlin,map,date);
        std::size_t files=0, changed=0, objects=0, splines=0, stops=0;
        std::string label;
        for (std::size_t i=0;i<map.tiles.size();++i) {
            if (map.tiles[i].terrain.empty()) continue;
            const auto tile=loader.load(i);
            files+=tile.chrono_files.size();
            changed+=!tile.chrono_files.empty();
            visited.insert(tile.chrono_files.begin(),tile.chrono_files.end());
            warnings.insert(tile.warnings.begin(),tile.warnings.end());
            objects+=tile.objects.size();
            splines+=tile.splines.size();
            stops+=tile.stops.size();
            for (const auto& stop:tile.stops) if (stop.id==381305) label=stop.name;
        }
        std::cout<<"Berlin "<<int(date.year())<<" files="<<files<<" tiles="<<changed<<" objects="<<objects
                 <<" splines="<<splines<<" stops="<<stops<<" 381305="<<label<<'\n';
        if (date.year()==year{1991}) check(label=="Bergstr","1991 stop label");
        if (date.year()==year{1994}) check(label=="Hahneberg","1994 stop label");
    }
    for (const auto& warning:warnings) std::cerr<<warning<<'\n';
    std::cout<<"Distinct Berlin overlay files="<<visited.size()<<" warnings="<<warnings.size()<<'\n';
    check(!visited.empty(),"missing installed Chrono files");
}
} // namespace

int main(int argc,char** argv) try {
    synthetic();
    if (argc==2) installed(Content(argv[1]));
    else if (argc>2) throw std::invalid_argument("usage: chrono-test [GAME_DIRECTORY]");
    std::cout<<"Native Chrono tests passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
