#version 450
#extension GL_GOOGLE_include_directive : require
#include "shadow.glsl"
#include "addressing.glsl"
layout(binding=2) uniform sampler2D albedo;
layout(binding=3) uniform sampler2D alphaMap;
layout(binding=4) uniform sampler2D coverage;
layout(location=0) in vec2 uv;
void main(){
    if(cutout) {
        vec2 t=uv*repeatScale;
        float alpha=opacity*(useAlphaMap ? materialSample(alphaMap,t).a : materialSample(albedo,t).a);
        if(useCoverage) alpha=opacity*texture(coverage,uv).a;
        if(alpha<=alphaReference) discard;
    }
}
