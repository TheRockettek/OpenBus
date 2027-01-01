#version 450
#extension GL_GOOGLE_include_directive : require
#include "motion.glsl"
#include "addressing.glsl"
#include "size_fade.glsl"
layout(binding=2) uniform sampler2D albedo;
layout(binding=3) uniform sampler2D alphaMap;
layout(binding=4) uniform sampler2D coverage;
layout(location=0) in vec2 uv;
layout(location=1) in vec4 previousClip;
layout(location=2) in vec4 currentClip;
layout(location=0) out vec4 field;
void main(){
    // Colour renders upward rows; this attachment renders top-left rows.
    if(!sizeFadeVisible(params.sizeFade, vec2(gl_FragCoord.x, params.extent.y-gl_FragCoord.y))) discard;
    if(params.cutout || params.blended) {
        vec2 t=uv*params.repeatScale;
        float alpha=params.opacity*(params.useAlphaMap?materialSample(alphaMap,t).a:materialSample(albedo,t).a);
        if(params.useCoverage) alpha=params.opacity*texture(coverage,uv).a;
        if(params.cutout?alpha<=params.alphaReference:alpha<.003) discard;
    }
    // Current-to-previous displacement in render-resolution pixels. Alpha is
    // a validity mask, and Z records device depth at the visible surface.
    bool valid=params.valid && !params.transparent && params.sizeFade>=1. && previousClip.w>0.;
    vec2 previousNDC=previousClip.xy/max(previousClip.w,.00001);
    valid=valid && all(lessThanEqual(abs(previousNDC),vec2(1.)));
    vec2 velocity=(previousNDC-currentClip.xy/currentClip.w)*params.extent*vec2(.5,-.5);
    field=vec4(valid?velocity:vec2(0.),gl_FragCoord.z,(valid?1.:0.)+((params.reservedFlags&1)!=0? .125:0.)+((params.reservedFlags&2)!=0? .25:0.));
}
