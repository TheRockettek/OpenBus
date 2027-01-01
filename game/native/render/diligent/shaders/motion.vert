#version 450
#extension GL_GOOGLE_include_directive : require
#include "motion.glsl"
layout(location=0) in vec3 position;
layout(location=1) in vec3 previousPosition;
layout(location=2) in vec2 texCoord;
layout(location=0) out vec2 uv;
layout(location=1) out vec4 previousClip;
layout(location=2) out vec4 currentClip;
void main(){
    currentClip=params.currentVP*(params.currentWorld*vec4(position,1.));
    previousClip=params.previousVP*(params.previousWorld*vec4(previousPosition,1.));
    // The primary colour target uses upward rows. Store the packed motion
    // field in conventional top-left rows for temporal consumers.
    gl_Position=currentClip;
    gl_Position.xy+=params.jitter*gl_Position.w;
    uv=vec2(params.reverseU?1.-texCoord.x:texCoord.x,texCoord.y)+params.slide;
}
