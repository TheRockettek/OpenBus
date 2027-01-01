#include "render/backend.hpp"

#include <iostream>
#include <stdexcept>

using namespace openbus;
using namespace openbus::render;
namespace {
void require(bool ok,const char* why) {if(!ok) throw std::runtime_error(why);}
std::shared_ptr<Mesh> face(float near,float offset=0) {
    auto mesh=std::make_shared<Mesh>();
    mesh->vertices={{{-1,-1,near}},{{0,1,near+offset}},{{1,-1,near}}};
    mesh->indices={0,1,2};
    mesh->parts={{0,3,0}};
    mesh->materials.emplace_back();
    return mesh;
}
}

int main() try {
    struct Video {
        Video() {require(SDL_Init(SDL_INIT_VIDEO),SDL_GetError());}
        ~Video(){SDL_Quit();}
    } video;
    const auto backend=desktop_backend();
    std::unique_ptr<SDL_Window,decltype(&SDL_DestroyWindow)> window(
        SDL_CreateWindow("Normals",320,240,backend.window_flags|SDL_WINDOW_HIDDEN),SDL_DestroyWindow);
    require(window!=nullptr,SDL_GetError());
    auto device=backend.open(window.get(),{},false);
    Frame f;
    f.width=320;f.height=240;
    f.camera.aspect=4.f/3;
    f.camera.near_plane=.5f;f.camera.far_plane=4.f;
    f.draws.emplace_back().mesh=face(2);
    f.draws.emplace_back().mesh=face(3,.5f);
    auto stats=device->render(f);
    const auto image=device->capture();
    const auto center=(120*320+160)*4;
    require(stats.calls==2 && stats.triangles==2,"triangle counts");
    require(image.rgba[center]==128 && image.rgba[center+1]==128 && image.rgba[center+2]==0 &&
            image.rgba[center+3]==255,"foreground normal and depth");
    require(image.rgba[0]==21,"background pixel");
    device->present();
    device->reset_cache();
    f.draws.resize(1);
    f.draws[0].mesh=face(.25f,1.5f);
    device->render(f);
    require(device->capture().rgba[center+1]>128,"triangle clipped at near plane");
    f.draws[0].mesh=face(4.1f);
    device->render(f);
    require(device->capture().rgba[center]==21,"far clip");
    std::cout<<"Alternate SDL backend, depth and clipping passed\n";
    return 0;
} catch(const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
