#include "render/plan.hpp"

#include <iostream>

namespace {
using namespace openbus;
using namespace openbus::render;
void check(bool ok,const char* message) {
    if(!ok) throw std::runtime_error(message);
}
void run() {
    for(std::size_t i=0;i<layers.size();++i) {
        const auto mask=parse_layers(layers[i].key);
        check(mask.count()==1 && mask[i] && layer_names(mask)==layers[i].key,"layer name round trip");
    }
    for(auto s:{"",",","Player","player,","weapons","sky,,fog"}) {
        bool failed=false;
        try {parse_layers(s);} catch(const std::invalid_argument&){failed=true;}
        check(failed,"invalid layer name");
    }
    check(layer_names(parse_layers("sky,roads,roads"))=="roads,sky","canonical selection");
    Frame f;
    f.width=640;f.height=360;
    f.environment.headlights=1;
    f.environment.rain=.7f;
    f.environment.precipitation_texture="rain.tga";
    f.environment.ground_wetness=.2f;
    auto mesh=std::make_shared<Mesh>();
    mesh->materials.resize(2);
    mesh->materials[0].texture=":mirror/0";
    mesh->materials[1].texture="fixture.tga";
    mesh->vertices={{{0,0,2},{0,1,0},0,0},{{1,0,2},{0,1,0},1,0},{{0,1,2},{0,1,0},0,1}};
    mesh->indices={0,1,2,0,2,1};
    mesh->parts={{0,3,0},{3,3,1}};
    {
        LayerScope player(f,Layer::Player);
        auto& d=f.draws.emplace_back();
        d.mesh=mesh;
        d.bindings.resize(2);
        d.bindings[1].bump_map="bump.tga";
        d.bindings[1].extra_light_maps={"deck.tga"};
        d.bindings[1].bump=.6f;
        auto& mirror=f.mirrors.emplace_back();
        mirror.texture=":mirror/0";
        mirror.width=mirror.height=128;
        f.contacts.emplace_back();
        f.flares.emplace_back();
        {
            LayerScope rider(f,Layer::Passengers,101,Layer::Player);
            f.draws.emplace_back().mesh=mesh;
        }
    }
    {
        LayerScope road(f,Layer::Roads,32);
        f.draws.emplace_back().mesh=mesh;
        f.contacts.emplace_back();
        f.lights.emplace_back();
    }
    auto counts=count_layers(f);
    check(counts[index(Layer::Player)]==1 && counts[index(Layer::Passengers)]==1 &&
          counts[index(Layer::Contacts)]==2 && counts[index(Layer::Textures)]==6,"layer counts");
    check(f.draws[1].source.id==101 && f.draws[2].source.id==32,"nested scope IDs");
    f.draws[0].freeze_materials();
    auto original=f;
    check(original.draws[0].shared_materials == f.draws[0].shared_materials,
          "immutable material arrays shared across frames");
    filter(f,parse_layers("player,sky,shadows,precipitation"));
    check(f.draws.size()==1 && f.contacts.size()==1 && f.lights.size()==1 && f.flares.empty() &&
          f.mirrors.empty() && !f.environment.sky_enabled && !f.environment.shadows && f.environment.headlights==0 &&
          f.environment.ground_wetness==.7f && f.environment.rain==0,"hidden parent and effects");
    check(f.draws[0].material(0).texture.empty() && !f.draws[0].material(1).texture.empty() &&
          !original.draws[0].material(0).texture.empty() && original.contacts.size()==2,"shared geometry untouched");
    f=original;
    filter(f,parse_layers("textures,contacts,fog,passengers"));
    check(f.draws.size()==2 && f.contacts.empty() && f.mirrors.empty() &&
          f.draws[0].material(1).texture.empty() && f.draws[0].bindings[1].bump_map.empty() &&
          f.draws[0].bindings[1].extra_light_maps.empty() && f.environment.precipitation_texture.empty() &&
          original.draws[0].material_bindings()[1].extra_light_maps.size()==1 &&
          f.draws[0].bindings[1].bump==0 && original.draws[0].material_bindings()[1].bump==.6f,"material overrides");
    const auto mask=parse_layers("lights,roads,player,sky");
    filter(f,mask);
    filter(f,mask);
    check(f.draws.empty() && f.contacts.empty() && f.lights.empty(),"idempotent removal");
    Planner planner;
    check(planner.prepare(f).main.visible==0,"empty scene can still render overlays");
}
}
int main() try {
    run();
    std::cout<<"Layer source IDs, filtering, resource isolation and empty scenes passed\n";
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
