#pragma once
#include "context.hpp"
#include <memory>
namespace openbus::render::diligent {
// NGX is optional at build time; only the selected supported device creates it.
class Dlss {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    explicit Dlss(const Context &);
    ~Dlss();
    static bool extensions(dg::EngineVkCreateInfo &);
    bool size(int width,int height,int scale,int &w,int &h);
    bool evaluate(dg::ITexture *color,dg::ITexture *velocity,dg::ITexture *depth,
                  dg::ITexture *bias,dg::ITexture *output,float jitter_x,float jitter_y,bool reset);
};
} // namespace openbus::render::diligent
