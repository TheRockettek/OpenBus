#include "world/traffic.hpp"
#include "world/detail.hpp"
#include "join_checks.hpp"

#include <algorithm>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

using namespace openbus;
using namespace openbus::world;

namespace {

void require(bool pass, const char* message) {
    if (!pass) throw std::runtime_error(message);
}

bool finite(Point3 p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }
void check_mesh(const Mesh& mesh) {
    for (auto& v : mesh.vertices) {
        require(finite(v.position) && finite(v.normal) && std::isfinite(v.u) && std::isfinite(v.v),
                "invalid generated vertex");
        require(std::abs(length(v.normal)-1) < 0.0001f,"invalid generated normal");
    }
    for (auto i : mesh.indices) require(i < mesh.vertices.size(),"invalid generated index");
    std::size_t total = 0;
    for (auto& p : mesh.parts) {
        require(p.material < mesh.materials.size(),"invalid generated material");
        require(p.first_index == total && p.index_count%3==0,"invalid primitive range");
        total += p.index_count;
    }
    require(total == mesh.indices.size(),"missing primitive range");
}

Point3 origin(const TerrainMap& map, const MapTile& tile, const MapTile& reference) {
    double z = (double(tile.z)-reference.z)*reference.width;
    if (map.world_coordinates) {
        z = 0;
        for (int j=std::min(tile.z,reference.z); j<std::max(tile.z,reference.z); ++j)
            z += TerrainMap::world_tile_width(j);
        if (tile.z < reference.z) z = -z;
    }
    return {float(tile.x-reference.x)*tile.width,0,float(z)};
}

struct RoadEnds {
    std::uint32_t next{};
    std::vector<Point3> start,finish;
};

// The stock Grundorf streets have square ends. Generate each visible strip
// separately so an already appended neighbour cannot supply a missing vertex.
// Measure the actual cross-section, including both levels of each kerb.
void collect_ends(std::map<std::uint32_t,RoadEnds>& ends,const Content& content,
                  const Spline& spline,Point3 offset) {
    if(spline.editor_only || spline.file.empty()) return;
    const auto shape=detail::read_spline(content,spline.file);
    if(shape.profiles.empty() || std::none_of(shape.paths.begin(),shape.paths.end(),
        [](const auto& p){return p.kind==0;})) return;
    Tile one;
    detail::append_spline(one,spline,shape,{});
    auto section=[&](float station) {
        std::vector<Point3> result;
        const auto centre=spline.point(0,0,station);
        const auto normal=spline.frame(0,0,station,false).vector({0,0,1});
        for(const auto& v:one.roads.vertices)
            if(std::abs(dot(v.position-centre,normal))<.001f) result.push_back(v.position+offset);
        require(!result.empty(),"empty spline cross-section");
        return result;
    };
    ends[spline.id]={spline.next,section(0),section(spline.length)};
}

float end_gap(const std::vector<Point3>& a,const std::vector<Point3>& b) {
    float gap=0;
    for(auto p:a) {
        float nearest=std::numeric_limits<float>::infinity();
        for(auto q:b) nearest=std::min(nearest,length(p-q));
        gap=std::max(gap,nearest);
    }
    return gap;
}

void inspect(const Content& content, const std::string& name) {
    auto folder = content.require("maps",name);
    auto map = TerrainMap::load(folder);
    Loader loader(content,folder,map);
    Traffic traffic(2026);
    std::size_t tiles=0, objects=0, splines=0, paths=0, stops=0, signals=0, water=0, junctions=0;
    std::size_t vertices=0, triangles=0, surface_count=0, missing=0, samples=0, conflicts=0;
    std::size_t mouths=0, walls=0, interior=0, road_gaps=0, walk_gaps=0, bay_samples=0;
    float max_road_gap=0, max_walk_gap=0;
    std::map<std::uint32_t,RoadEnds> ends;
    std::set<std::string> warnings;
    std::vector<std::pair<std::uint32_t,int>> lamps;
    auto& reference = map.tiles.at(map.spawns.empty() ? 0 : map.spawns.front().tile);
    for (std::size_t index=0; index<map.tiles.size(); ++index) {
        const auto& location = map.tiles[index];
        if (location.terrain.empty()) continue;
        auto tile = loader.load(index);
        const auto offset=origin(map,location,reference);
        traffic.add(tile,offset);
        std::set<std::uint32_t> road_ids;
        for (const auto& s : tile.splines) {
            if (!s.editor_only) road_ids.insert(s.id);
            if(name=="Grundorf") collect_ends(ends,content,s,offset);
        }
        for (auto& o : tile.objects) {
            require(!o.file.empty() && std::filesystem::is_regular_file(o.file),"missing resolved object");
            require(finite(o.transform.point({})),"nonfinite object position");
            if (o.signal >= 0) lamps.emplace_back(o.variable_parent,o.signal);
            if (o.surface) {
                auto before = tile.surfaces.size();
                const auto first=tile.roads.indices.size();
                tile.add_junction(o); // Exercises public path fallback without reading a mesh.
                for(const auto& port:tile.approaches) {
                    if(port.object_id!=o.id || first==tile.roads.indices.size()) continue;
                    const auto join=test::inspect_join(tile.roads,first,port);
                    ++mouths;
                    walls+=join.walls;
                    interior+=join.interior_walls;
                    road_gaps+=join.road_gap>.001f;
                    walk_gaps+=join.walk_gap>.001f;
                    max_road_gap=std::max(max_road_gap,join.road_gap);
                    max_walk_gap=std::max(max_walk_gap,join.walk_gap);
                    if((name=="Grundorf" || name=="Berlin-Spandau") &&
                       (join.walls || join.road_gap>.001f || join.walk_gap>.001f)) {
                        std::cerr << name << " tile " << location.x << ',' << location.z
                                  << " object " << o.id << " mouth at " << port.position.x << ','
                                  << port.position.z << " transverse walls=" << join.walls
                                  << " road gap=" << join.road_gap << " walk gap=" << join.walk_gap << '\n';
                    }
                }
                if (name=="Grundorf" && o.id==4176 && location.x==0 && location.z==-1 &&
                    o.file.filename()=="Einm_See_Paewesiner.sco") {
                    for (const auto x:{244.5f,254.65f}) {
                        const auto walk=tile.road_height(x,101.5f,.25f);
                        require(walk && std::abs(*walk-.25f)<.01f,"corner pavement discontinuity");
                    }
                    const auto road=tile.road_height(249.5f,101.5f,.1f);
                    require(road && std::abs(*road-.1f)<.01f,"corner raised the through lane");
                }
                if (name=="Berlin-Spandau" && o.id==3211118 && location.x==2394 && location.z==11288 &&
                    o.file.filename()=="Extra_Loop_Nerv.sco") {
                    // In object space the parallel bay and through paths
                    // run at Z -6.906 and -1.5. Walk three lines along the
                    // unmarked strip between them, including section joins.
                    for(int x=42;x<=110;++x) for(float z:{-4.65f,-4.2f,-3.75f}) {
                        const auto p=o.transform.point({float(x),.1f,z});
                        const auto h=tile.road_height(p.x,p.z,p.y);
                        require(h && std::abs(*h-p.y)<.01f,"Nervenklinik stop bay discontinuity");
                        ++bay_samples;
                    }
                    // The kerb lies near Z -8.745, midway between the
                    // bay path and the stop-side pedestrian centreline.
                    for(int x=45;x<=108;++x) {
                        const auto a=o.transform.point({float(x),.1f,-8.66f});
                        const auto b=o.transform.point({float(x),.25f,-8.83f});
                        const auto lane=tile.road_height(a.x,a.z,a.y);
                        const auto walk=tile.road_height(b.x,b.z,b.y);
                        require(lane && walk && std::abs(*lane-a.y)<.01f && std::abs(*walk-b.y)<.01f,
                                "Nervenklinik stop kerb misplaced");
                    }
                }
                if (tile.surfaces.size()!=before) {
                    ++junctions;
                    road_ids.insert(o.id);
                }
            }
        }
        check_mesh(tile.roads);
        check_mesh(tile.water_mesh);
        for (const auto& path : tile.paths) {
            require(path.points.size()>=2,"short lane path");
            for (auto p : path.points) require(finite(p),"nonfinite path position");
            if (path.kind!=0 || !road_ids.contains(path.object_id)) continue;
            for (std::size_t i=1; i<path.points.size(); ++i) {
                auto p = (path.points[i]+path.points[i-1])*0.5f;
                auto h = tile.road_height(p.x,p.z,p.y);
                if (!h) ++missing;
                else if (std::abs(*h-p.y)>0.2f) ++conflicts;
                ++samples;
            }
        }
        ++tiles;
        objects += tile.objects.size();
        splines += tile.splines.size();
        paths += tile.paths.size();
        stops += tile.stops.size();
        signals += tile.signals.size();
        water += !tile.water_mesh.vertices.empty();
        vertices += tile.roads.vertices.size();
        triangles += tile.roads.indices.size()/3;
        surface_count += tile.surfaces.size();
        warnings.insert(tile.warnings.begin(),tile.warnings.end());
    }
    std::size_t linked=0;
    float max_link_gap=0;
    for(const auto& [id,s]:ends) {
        const auto other=ends.find(s.next);
        if(other==ends.end()) continue;
        ++linked;
        const auto& next=other->second.start;
        const float gap=std::max(end_gap(s.finish,next),end_gap(next,s.finish));
        if(gap>.001f) std::cerr << "spline endpoints " << id << " -> " << s.next << " differ by " << gap << " m\n";
        max_link_gap=std::max(max_link_gap,gap);
    }
    traffic.connect();
    std::size_t bound=0;
    for (auto [owner,signal] : lamps) bound += traffic.aspect(owner,signal) >= 0;
    const auto stats = traffic.stats();
    Point3 focus = map.spawns.empty() ? Point3{} : map.spawns.front().position;
    const auto bus = Mat4::translation(focus);
    traffic.step(0,bus);
    traffic.spawn(24,24,focus,550);
    std::size_t initial = traffic.agents().size();
    for (int i=0; i<100; ++i) traffic.step(0.1f,bus);
    std::size_t moving=0;
    for (auto& a : traffic.agents()) {
        require(finite(a.transform.point({})) && std::isfinite(a.speed),"nonfinite traffic state");
        moving += !a.stopped;
    }
    std::cout << name << "\n  terrain tiles=" << tiles << " water=" << water << " objects=" << objects
              << " splines=" << splines << " paths=" << paths << " stops=" << stops
              << " groups=" << signals << " lamps=" << bound << '/' << lamps.size()
              << "\n  junctions=" << junctions << " vertices=" << vertices << " triangles=" << triangles
              << " contact triangles=" << surface_count
              << "\n  mouths=" << mouths << " transverse wall triangles=" << walls << " interior=" << interior
              << " road gaps >1mm=" << road_gaps << " walk gaps >1mm=" << walk_gaps
              << " largest gaps (m)=" << max_road_gap << '/' << max_walk_gap
              << " stop bay samples=" << bay_samples << "\n  vehicle lane samples=" << samples
              << " missing=" << missing << " height differences >20cm=" << conflicts
              << "\n  directed lanes=" << stats.lanes << " links=" << stats.connections
              << " sources=" << stats.sources << " exits=" << stats.exits
              << " agents=" << initial << " moving after 10s=" << moving << '\n';
    if(name=="Grundorf") {
        std::cout << "  visible road splines=" << ends.size() << " direct joins=" << linked
                  << " largest vertex gap (m)=" << max_link_gap << '\n';
        require(linked>0 && max_link_gap<=.001f,"disconnected spline edge");
    }
    for (auto& warning : warnings) std::cout << "  warning: " << warning << '\n';
    require(tiles>0,"empty map");
    if (name=="Grundorf" || name=="Berlin-Spandau") {
        require(paths>0 && stats.connections>0 && bound>0 && moving>0,"incomplete installed road network");
        require(mouths>0 && !walls && !road_gaps && !walk_gaps,"incomplete or obstructed junction mouth");
        require(samples>0 && !missing && !conflicts,"vehicle lane leaves its expected road surface");
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: world-verify GAME_DIRECTORY MAP_NAME [MAP_NAME ...]\n";
        return 2;
    }
    try {
        Content content(argv[1]);
        for (int i=2; i<argc; ++i) inspect(content,argv[i]);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
