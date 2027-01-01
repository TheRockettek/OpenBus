#pragma once

#include "inspector.hpp"

namespace openbus::actors {
struct Viewer {
    explicit Viewer(Inspector& value):view(value){}
    render::Frame draw(int width,int height);
    bool down(float x,float y);
    void move(float x,float y);
    void up();
    void zoom(float amount);
    void choose(Activity activity);
    void snapshot();
    void pose_reset();
    void aim(bool hand);
    void page(int tab);
    void detail();

    Inspector& view;
    int tab=0;
private:
    struct Hit {
        float x,y,w,h;
        std::function<void(float)> change;
        bool drag;
    };
    std::vector<Hit> items;
    Hit held{};
    float mouse_x=-1,mouse_y=-1,scale=1,view_edge=0;
    bool orbit=false;
    std::shared_ptr<const Mesh> studio,stool,umbrella;
    void stage(render::Frame&,float panel);
    void controls(render::Frame&,float panel);
    void bones(render::Frame&,float panel);
};
} // namespace openbus::actors
