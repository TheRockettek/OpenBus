#pragma once

#include "scene.hpp"

#include <algorithm>

namespace openbus::render {

// Texture addressing belongs to the draw binding. Two packets can use the
// same image with different samplers without duplicating its pixel storage.
struct SamplerKey {
    enum class Mode { Repeat, Edge, Border };
    Mode mode=Mode::Repeat;
    std::array<std::uint8_t,4> rgba{};
    friend bool operator==(const SamplerKey&,const SamplerKey&)=default;
};

inline SamplerKey sampler_key(const MaterialBinding& binding) {
    if (binding.border) return {SamplerKey::Mode::Border,*binding.border};
    return {binding.clamp ? SamplerKey::Mode::Edge : SamplerKey::Mode::Repeat,{}};
}

struct SampleUV {
    float u{},v{};
    std::optional<float> border_alpha;
};

// CPU visibility queries use a nearest sample. Return coordinates in [0,1)
// or the constant border alpha, including a fully transparent zero.
inline SampleUV nearest_uv(const MaterialBinding* binding,float u,float v) {
    if (binding) {
        if (binding->reverse_u) u=1-u;
        u=(u+binding->u_offset)*binding->texture_scale;
        v=(v+binding->v_offset)*binding->texture_scale;
    }
    if (!std::isfinite(u) || !std::isfinite(v)) return {0,0,0.f};
    if (binding && binding->border && (u<0 || u>=1 || v<0 || v>=1))
        return {0,0,(*binding->border)[3]/255.f};
    const auto wrap=[&](float w) {
        const auto last=std::nextafter(1.f,0.f);
        return binding && binding->clamp ? std::clamp(w,0.f,last) : std::min(w-std::floor(w),last);
    };
    return {wrap(u),wrap(v),{}};
}
} // namespace openbus::render
