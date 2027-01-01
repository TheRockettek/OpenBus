#version 450
#extension GL_GOOGLE_include_directive : require
layout(std140,binding=0) uniform Params { vec4 metrics; vec4 quality; };
#define SMAA_GLSL_4 1
#define SMAA_RT_METRICS metrics
#define SMAA_THRESHOLD quality.x
#define SMAA_MAX_SEARCH_STEPS quality.y
#define SMAA_MAX_SEARCH_STEPS_DIAG quality.z
#define SMAA_CORNER_ROUNDING quality.w
#include "smaa/SMAA.hlsl"

layout(binding=2) uniform sampler2D edgesTex;
layout(binding=3) uniform sampler2D areaTex;
layout(binding=4) uniform sampler2D searchTex;
layout(location=0) out vec4 result;
void main(){
    vec2 uv=gl_FragCoord.xy*metrics.xy;
    vec2 pixel;
    vec4 offset[3];
    SMAABlendingWeightCalculationVS(uv,pixel,offset);
    result=SMAABlendingWeightCalculationPS(uv,pixel,offset,edgesTex,areaTex,searchTex,vec4(0.));
}
