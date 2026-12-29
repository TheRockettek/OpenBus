#pragma once

#include "render/frame.hpp"

namespace openbus::app {
struct Canvas {
    render::Overlay& out;
    float scale,w,h;
    static float factor(int width,int height) {
        return std::clamp(std::min(static_cast<float>(width)/1152.f,static_cast<float>(height)/675.f),.01f,3.f);
    }
    explicit Canvas(render::Frame& f):out(f.ui),scale(factor(f.width,f.height)) {
        w=static_cast<float>(f.width)/scale;h=static_cast<float>(f.height)/scale;
    }
    void box(float x,float y,float width,float height,render::Color color,float radius=0) {
        out.box(x*scale,y*scale,width*scale,height*scale,color,radius*scale);
    }
    void line(float x,float y,float x2,float y2,render::Color color,float width=1) {
        out.line(x*scale,y*scale,x2*scale,y2*scale,color,width*scale);
    }
    void text(float x,float y,float size,const std::string& line,render::Color color=render::rgb(0xf5f8f3),float max=0) {
        out.text(x*scale,y*scale,size*scale,line,color,max*scale);
    }
};

} // namespace openbus::app
