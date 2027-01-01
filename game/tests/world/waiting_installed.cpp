// Run against an existing map without loading any graphics or changing content.
#include "world/origins.hpp"
#include "world/world.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

using namespace openbus;

int main(int argc,char** argv) try {
    if(argc!=3) throw std::runtime_error("usage: waiting-verify GAME MAP");
    const Content content(argv[1]);
    const auto folder=content.find("Maps",argv[2]);
    if(folder.empty()) throw std::runtime_error("missing map");
    auto map=TerrainMap::load(folder);
    world::Loader loader(content,folder,map);
    const auto origins=world::tile_origins(map,0);
    std::vector<std::vector<world::WaitingArea>> areas(map.tiles.size());
    std::vector<std::vector<world::Stop>> stops(map.tiles.size());
    std::vector<world::WaitingRegion> regions;
    std::size_t objects=0,standing=0,seats=0;
    for(std::size_t i=0;i<map.tiles.size();++i) {
        if(map.tiles[i].terrain.empty()) continue;
        auto tile=loader.load(i);
        areas[i]=std::move(tile.waiting_areas);
        stops[i]=std::move(tile.stops);
        regions.push_back({i,origins[i],areas[i]});
        objects+=areas[i].size();
        for(const auto& area:areas[i]) for(const auto& place:area.places) {
            const auto p=place.position;
            if(!std::isfinite(p.x+p.y+p.z+place.heading+place.height))
                throw std::runtime_error("invalid passenger position on "+map.tiles[i].filename);
            if(place.height>0) ++seats;
            else ++standing;
        }
    }
    std::size_t total=0,matched=0,left=0,neighbours=0,boarding=0,boarding_matched=0;
    for(const auto& r:regions) {
        for(const auto& s:stops[r.index]) {
            ++total;
            const auto layout=world::waiting_layout(map,r.index,s,regions);
            if(layout.side<0) ++left;
            if(s.side<=1 && (layout.side<0)!=(map.left_hand_traffic!=(s.side==1)))
                throw std::runtime_error("wrong traffic side at stop "+std::to_string(s.id));
            const auto local=world::waiting_layout(map,r.index,s,std::span{&r,1});
            if(local.places.size()>layout.places.size()) throw std::runtime_error("lost a local waiting area");
            if(local.places.size()<layout.places.size()) ++neighbours;
            if(!layout.places.empty()) ++matched;
            if(s.boarding_max>0 || s.boarding_min>0) {
                ++boarding;
                if(!layout.places.empty()) ++boarding_matched;
            }
            std::cout<<s.id<<'\t'<<map.tiles[r.index].filename<<'\t'<<s.name<<'\t'
                     <<layout.side<<'\t'<<layout.places.size()<<'\t'<<local.places.size()<<'\t'
                     <<s.boarding_max<<'\n';
        }
    }
    std::cerr<<argv[2]<<" tiles="<<regions.size()<<" objects="<<objects<<" standing="<<standing
             <<" seats="<<seats<<" stops="<<total<<" matched="<<matched<<" left="<<left
             <<" across_tiles="<<neighbours<<" boarding_stops="<<boarding
             <<" boarding_matched="<<boarding_matched<<'\n';
    if(!matched || !standing || (key(argv[2])=="london" && (!map.left_hand_traffic || !neighbours)))
        throw std::runtime_error("waiting area coverage unavailable");
    return 0;
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
