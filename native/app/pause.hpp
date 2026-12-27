
#pragma once

#include "render/frame.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace openbus::app {

// Tform_menu2 uses a fixed 420 by 496 client, with more space above
// and below than between items. Picking must use the same rounded edges
// as the rasterizer, particularly in short windows and at high DPI.
struct PauseForm {
    struct Row {float top,height;const char* caption;};
    static constexpr std::array<Row,5> rows{{
        {46,51,"Back to the game"}, {136,49,"New game"}, {224,49,"Save game"},
        {312,49,"Options"}, {400,49,"Quit OMSI"}
    }};
    float x,y,scale;
    PauseForm(int width,int height) {
        const float w=static_cast<float>(width),h=static_cast<float>(height);
        scale=std::min({std::max(1.f,std::floor(h/850.f)),w/420.f,h/496.f});
        x=std::floor((w-420*scale)/2);
        y=std::floor((h-496*scale)/2);
    }
    float left(float units) const {return x+std::round(scale*units);}
    float top(float units) const {return y+std::round(scale*units);}
    int hit(float px,float py) const {
        if(px>=left(30) && px<left(385)) {
            for(std::size_t i=0;i<rows.size();++i)
                if(py>=top(rows[i].top) && py<top(rows[i].top+rows[i].height)) return static_cast<int>(i);
        }
        return -1;
    }
    void draw(render::Overlay& out,int current,int pressed) const {
        using render::rgb;
        out.box(x,y,left(420)-x,top(496)-y,rgb(0xff7e15));
        for(std::size_t i=0;i<rows.size();++i) {
            const auto& r=rows[i];
            const bool hot=static_cast<int>(i)==current;
            const auto color=hot?rgb(pressed==current?0xf0ac0e:0xec2c07):rgb(0x962a03);
            const auto w=left(385)-left(30),h=top(r.top+r.height)-top(r.top);
            out.box(left(30),top(r.top),w,h,color);
            out.text(left(30),top(r.top)+(h-27*scale)*.5f,24*scale,r.caption,
                     rgb(0xffffff),w,render::Overlay::Align::Center);
        }
    }
};
} // namespace openbus::app
