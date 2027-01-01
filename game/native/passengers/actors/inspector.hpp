#pragma once

#include "actor.hpp"
#include "content.hpp"
#include "render/frame.hpp"

namespace openbus::actors {
namespace fs=std::filesystem;

struct Options {
    fs::path root,file,capture,save_pose;
    bool headless=false,hidden=false,list=false,audit=false,palette=false,controls=false;
    int width=1280,height=800,frames=0,page=0;
    std::size_t livery=0;
    float ratio=1;
};

class Inspector {
public:
    explicit Inspector(const Content& content);
    std::string path() const;
    void load(const fs::path& file,float ratio,std::size_t livery);
    void next(int direction);
    void next_livery();
    void tick(float seconds);
    void update(bool snap=true,float seconds=0);
    void report(bool matrices) const;
    int audit();

    const Content& content;
    assets::Library library;
    std::vector<fs::path> files;
    std::shared_ptr<const assets::Model> model;
    std::unique_ptr<Rig> rig;
    std::size_t index=0,livery=0;
    float ratio=1;
    Actions actions;
    Links links;
    float manual=0,speed=.5f;
    Pose pose;
    Palette palette;
    std::vector<assets::Instance> instances;
    bool running=false,show_joints=true,show_panel=true;
    float yaw=18,pitch=6,zoom=1;
    std::string notice;
};

#ifdef OPENBUS_ACTOR_DESKTOP
void desktop(Inspector&,const Options&);
#endif
} // namespace openbus::actors
