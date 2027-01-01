#version 450
#extension GL_GOOGLE_include_directive : require
#include "shadow.glsl"
#include "addressing.glsl"
#ifdef OPENBUS_TEXTURE_SLOTS
#define albedo packetImage(0)
#define alphaMap packetImage(1)
#define coverage packetImage(2)
#else
layout(binding=2) uniform sampler2D albedo;
layout(binding=3) uniform sampler2D alphaMap;
layout(binding=4) uniform sampler2D coverage;
#endif
layout(location=0) in vec2 uv;
void main(){
    if(params.cutout) {
        vec2 t=uv*params.repeatScale;
        float alpha=params.opacity*(params.useAlphaMap ? materialSample(alphaMap,t).a : materialSample(albedo,t).a);
        if(params.useCoverage) alpha=params.opacity*texture(coverage,uv).a;
        if(alpha<=params.alphaReference) discard;
    }
}
