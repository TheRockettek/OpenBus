#pragma once

#include "content.hpp"
#include "render/frame.hpp"

#include <array>
#include <string_view>

namespace openbus::app {

// Optional data from the installed form. There is no Windows loader and
// missing resources fall back to text buttons. No image leaves memory.
struct MenuIcons {
    enum State:std::size_t { Normal, Hover, Active, Disabled };
    using Icon=std::shared_ptr<const Image>;
    std::array<std::array<Icon,20>,4> icons{};
    std::array<Icon,2> arrows{};

    explicit MenuIcons(const Content&);
    static Icon tile(std::string_view stream,int width,int height,int index);
    bool picture(render::Frame&,State state,int index,float x,float y,float scale) const;
    bool arrow(render::Frame&,bool expanded,float x,float y,float scale) const;
};

struct IconLayout {
    float x,y,scale;
    explicit IconLayout(int width,int height);
    float left(int slot) const {return x+scale*(25+79*static_cast<float>(slot%5));}
    float top(int slot) const {return y+scale*(11+81*static_cast<float>(slot/5));}
    int hit(float px,float py) const;
    bool arrow(float px,float py) const;
};
} // namespace openbus::app
