#include "assets/assets.hpp"
#include "world/collision.hpp"

#include <iostream>
#include <map>
#include <set>
#include <stdexcept>

using namespace openbus;
using namespace openbus::world;
namespace fs=std::filesystem;

namespace {
void require(bool pass,const std::string& why) {
    if(!pass) throw std::runtime_error(why);
}

void check_boxes(const Instance& object,CollisionIndex& index) {
    const auto approach=[&](float distance) {
        return object.transform*Mat4::translation(object.box_centre+Point3{0,0,distance});
    };
    // A 5 cm cube starts a metre away from the body's near face. Move
    // 2 m along local Z and require the analytically known entry time.
    const auto from=approach(-.5f*object.box_size.z-1);
    const auto to=approach(-.5f*object.box_size.z+1);
    const auto hit=index.sweep(from,to,{.05f,.05f,.05f},{});
    const auto normal=normalized(object.transform.vector({0,0,-1}));
    require(hit && hit->id==object.id && std::abs(hit->fraction-.4875f)<.002f &&
            dot(hit->normal,normal)>.995f,"box contact mismatch on "+object.file.string());
}

void check_faces(const Instance& object,CollisionIndex& index,const Mesh& mesh) {
    for(std::size_t i=0;i<mesh.indices.size();i+=3) {
        const auto point=[&](std::size_t j) {
            return object.transform.point(mesh.vertices.at(mesh.indices[i+j]).position);
        };
        const auto a=point(0), b=point(1), c=point(2);
        const auto normal=normalized(cross(b-a,c-a));
        if(std::abs(normal.y)>.75f || dot(normal,normal)<.99f) continue;
        const auto centre=(a+b+c)/3;
        // Start close to a real triangle. Nearby faces on the same
        // object may be closer than the selected triangle.
        const auto from=Mat4::translation(centre+normal*.08f);
        const auto to=Mat4::translation(centre-normal*.08f);
        const auto hit=index.sweep(from,to,{.01f,.01f,.01f},{});
        if(hit && hit->id==object.id && hit->fraction<=.51f && dot(hit->normal,normal)>.95f) return;
    }
    throw std::runtime_error("no testable vertical face in "+object.collision.string());
}

void verify(const Content& content,const std::string& name) {
    auto folder=content.require("maps",name);
    auto map=TerrainMap::load(folder);
    Loader loader(content,folder,map);
    assets::Library assets(content);
    std::map<fs::path,std::shared_ptr<const Mesh>> meshes;
    std::set<fs::path> tested;
    const auto read=[&](const fs::path& path) {
        auto [item,fresh]=meshes.try_emplace(path);
        if(fresh) {
            try {item->second=assets.mesh(path);}
            catch(const std::runtime_error&) {} // e.g. unavailable protected local models
        }
        return item->second;
    };
    CollisionIndex index,isolated;
    CollisionStats total;
    std::size_t probes=0;
    for(std::size_t i=0;i<map.tiles.size();++i) {
        if(map.tiles[i].terrain.empty()) continue;
        auto tile=loader.load(i);
        index.add(tile,{},read);
        auto stats=index.stats();
        require(stats.tiles==1,"stale tile in collision index");
        ++total.tiles;
        total.boxes+=stats.boxes;
        total.faces+=stats.faces;
        total.meshes+=stats.meshes;
        total.unavailable+=stats.unavailable;
        for(const auto& object:tile.objects) {
            if(object.box_size.x<=0 && (object.collision.empty() || tested.contains(object.collision))) continue;
            Tile one;
            one.objects.push_back(object);
            isolated.add(one,{},read);
            if(isolated.stats().boxes) {
                check_boxes(object,isolated);
                ++probes;
            } else if(isolated.stats().meshes) {
                check_faces(object,isolated,*meshes.at(object.collision));
                tested.insert(object.collision);
            }
        }
        index.remove(i);
        require(index.stats().tiles==0,"collision tile was retained after removal");
    }
    require(total.tiles>0 && total.boxes==probes,"missed installed collision boxes");
    if(name=="Grundorf" || name=="Berlin-Spandau") require(probes>0,"no installed collision boxes");
    if(name=="Berlin-Spandau") require(!tested.empty(),"no readable Berlin collision meshes");
    std::cout<<name<<" tiles="<<total.tiles<<" boxes="<<total.boxes<<" meshes="<<total.meshes
             <<" faces="<<total.faces<<" unavailable="<<total.unavailable
             <<" box_probes="<<probes<<" distinct_mesh_probes="<<tested.size()<<'\n';
}
}
int main(int argc,char** argv) {
    if(argc<3) {
        std::cerr<<"usage: collision-verify GAME_DIRECTORY MAP_NAME [MAP_NAME ...]\n";
        return 2;
    }
    try {
        Content content(argv[1]);
        for(int i=2;i<argc;++i) verify(content,argv[i]);
    } catch(const std::exception& error) {
        std::cerr<<error.what()<<'\n';
        return 1;
    }
}
