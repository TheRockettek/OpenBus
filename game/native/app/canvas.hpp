#pragma once

#include "render/theme.hpp"
#include "ui_scale.hpp"

namespace openbus::app {
struct Canvas {
    render::Overlay& out;
    float scale,w,h;
    static float factor(int width,int height,bool flexible=false) {
        const float fit = std::min(static_cast<float>(width)/1152.f,static_cast<float>(height)/675.f);
        // Fixed-size panels must fit; the anchored driving HUD can also grow.
        const float requested = interface_scale(width, height);
        const float preference = flexible ? requested : std::min(1.f, requested);
        return std::clamp(fit * preference,.01f,3.f);
    }
    explicit Canvas(render::Frame& f,bool flexible=false):out(f.ui),scale(factor(f.width,f.height,flexible)) {
        w=static_cast<float>(f.width)/scale;h=static_cast<float>(f.height)/scale;
    }
    void box(float x,float y,float width,float height,render::Color color,float radius=0) {
        out.box(x*scale,y*scale,width*scale,height*scale,color,radius*scale);
    }
    void window(float x,float y,float width,float height,bool live=false) {
        // Leave more of the road visible while the simulation is running.
        box(0,0,w,h,live ? render::rgb(0x05090d,.32f) : theme::veil);
        box(x-1,y-1,width+2,height+2,theme::line);
        box(x,y,width,height,theme::surface);
    }
    void line(float x,float y,float x2,float y2,render::Color color,float width=1) {
        out.line(x*scale,y*scale,x2*scale,y2*scale,color,width*scale);
    }
    void text(float x,float y,float size,const std::string& line,render::Color color=theme::text,float max=0,
              render::Overlay::Align align=render::Overlay::Align::Left) {
        out.text(x*scale,y*scale,size*scale,line,color,max*scale,align);
    }
};

} // namespace openbus::app
