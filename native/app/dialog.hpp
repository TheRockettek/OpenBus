#pragma once

#include "render/frame.hpp"

#include <algorithm>
#include <cmath>

namespace openbus::app::dialog {

using render::rgb;
using render::Color;
using Align=render::Overlay::Align;
inline constexpr auto face=rgb(0xf0f0f0),paper=rgb(0xffffff),text=rgb(0x000000),edge=rgb(0x808080);
inline constexpr auto light=rgb(0xffffff),shadow=rgb(0xa0a0a0),muted=rgb(0x505050),link=rgb(0x000080);
inline constexpr auto selected=rgb(0x3399ff),highlight=rgb(0x0066b4),warning=rgb(0x992000);

struct Rect {
    float x,y,w,h;
    bool contains(float px,float py) const {return px>=x && py>=y && px<x+w && py<y+h;}
    Rect inset(float n) const {return {x+n,y+n,w-n*2,h-n*2};}
};

// The recovered coordinates refer to a form's client, without its caption.
// Work in client pixels. Cover the same device pixels on both sides of a
// shared edge by rounding endpoints, including on short and HiDPI screens.
struct Layout {
    float x,y,scale,width,height;
    Layout(int w,int h,float cw,float ch):width(cw),height(ch) {
        const float fw=static_cast<float>(w),fh=static_cast<float>(h);
        const float preferred=std::max(1.f,std::round(fh/900.f));
        scale=std::min({fw/(width+4),fh/(height+22),preferred});
        x=std::floor((fw-scale*width)*.5f);
        y=std::floor((fh-scale*(height-18))*.5f);
    }
    float left(float vx) const {return std::round(x+vx*scale);}
    float top(float vy) const {return std::round(y+vy*scale);}
    bool inside(Rect r,float px,float py) const {
        return px>=left(r.x) && py>=top(r.y) && px<left(r.x+r.w) && py<top(r.y+r.h);
    }
    Rect close_box() const {return {width-15,-17,14,15};}
};

struct Form:Layout {
    render::Overlay& ui;
    Form(render::Frame& f,float cw,float ch):Layout(f.width,f.height,cw,ch),ui(f.ui) {}
    void fill(Rect r,Color color) const {
        const auto u=left(r.x),v=top(r.y);
        ui.box(u,v,left(r.x+r.w)-u,top(r.y+r.h)-v,color);
    }
    void rule(float x1,float y1,float x2,float y2,Color color) const {
        ui.line(left(x1),top(y1),left(x2),top(y2),color,std::max(1.f,scale));
    }
    void label(float x0,float y0,std::string value,float limit=0,Color color=text,float size=12,
               Align align=Align::Left) const {
        ui.text(left(x0),top(y0),size*scale,std::move(value),color,limit*scale,align);
    }
    void center(Rect r,std::string value,Color color=text,float size=12) const {
        label(r.x+3,r.y+(r.h-1.14f*size)/2,std::move(value),r.w-6,color,size,Align::Center);
    }
    void frame(Rect r,Color outline,Color background) const {
        fill(r,outline);
        fill(r.inset(std::max(1.f,.8f/scale)),background);
    }
    void bevel(Rect r,bool raised=true,Color inside=face) const {
        const float t=std::max(1.f,.8f/scale);
        fill(r,raised?edge:light);
        fill({r.x,r.y,r.w-t,r.h-t},raised?light:edge);
        fill(r.inset(t),inside);
    }
    void button(Rect r,std::string value,bool focus=false,bool enabled=true,float size=12) const {
        if(focus) {fill(r,text);r=r.inset(1);}
        bevel(r);
        center(r,std::move(value),enabled?text:edge,size);
    }
    void field(Rect r,std::string value,bool focus=false,bool combo=false,float size=12) const {
        bevel(r,false,paper);
        const float available=r.w-(combo?19.f:2.f);
        if(focus) fill({r.x+2,r.y+2,available-2,r.h-4},selected);
        label(r.x+4,r.y+(r.h-size*1.14f)/2,std::move(value),available-6,focus?paper:text,size);
        if(combo) arrow({r.x+r.w-18,r.y+2,16,r.h-4},1);
    }
    void arrow(Rect r,int dir) const {
        bevel(r);
        for(int i=0;i<4;++i) {
            auto n=static_cast<float>(i);
            fill({r.x+r.w/2-3+n,r.y+r.h/2+(n-1.5f)*static_cast<float>(dir),7-2*n,1},text);
        }
    }
    void spinner(Rect r,std::string value,bool focus) const {
        field({r.x,r.y,r.w-15,r.h},std::move(value),focus);
        arrow({r.x+r.w-15,r.y,15,11},-1);
        arrow({r.x+r.w-15,r.y+11,15,r.h-11},1);
    }
    void window(std::string title,bool close=true) const {
        bevel({-2,-20,width+4,height+22});
        fill({0,-18,width,18},selected);
        label(4,-16,std::move(title),width-26,text);
        if(close) {
            const auto r=close_box();
            bevel(r);
            rule(r.x+4,-13,r.x+10,-6,text);
            rule(r.x+4,-6,r.x+10,-13,text);
        }
    }
    void group(Rect r,std::string caption,float label_width) const {
        bevel({r.x,r.y+6,r.w,r.h-6},false);
        bevel({r.x+1,r.y+7,r.w-2,r.h-8});
        fill({r.x+7,r.y,label_width,14},face);
        label(r.x+10,r.y,std::move(caption),label_width-6);
    }
    void check(Rect r,std::string caption,bool checked,bool focus=false) const {
        float mid=r.y+r.h*.5f;
        bevel({r.x,mid-6,13,13},false,paper);
        if(checked) {
            for(float dy:{-1.f,0.f,1.f}) {
                rule(r.x+3,mid+dy,r.x+6,mid+3+dy,text);
                rule(r.x+6,mid+3+dy,r.x+10,mid-3+dy,text);
            }
        }
        if(focus) frame({r.x+16,mid-9,r.w-16,18},shadow,face);
        label(r.x+19,mid-7,std::move(caption),r.w-22);
    }
    void slider(Rect r,float fraction,bool focus=false) const {
        if(focus) frame(r,shadow,face);
        bevel({r.x+8,r.y+9,r.w-16,4},false);
        for(int i=0;i<=10;++i) {
            const auto dx=(r.w-16)*static_cast<float>(i)/10;
            fill({r.x+8+dx,r.y+18,1,i%5==0?5.f:3.f},edge);
        }
        const auto dx=(r.w-16)*std::clamp(fraction,0.f,1.f);
        bevel({r.x+3+dx,r.y+3,11,15});
    }
    void tabs(Rect r,std::string caption,bool current) const {
        if(current) {
            bevel({r.x,r.y-2,r.w,r.h+3});
            fill({r.x+1,r.y+r.h-2,r.w-2,4},face);
        } else bevel(r,true,rgb(0xe1e1e1));
        center(r,std::move(caption));
    }
};
} // namespace openbus::app::dialog
