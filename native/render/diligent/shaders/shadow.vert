#version 450
#extension GL_GOOGLE_include_directive : require
#include "shadow.glsl"
layout(location=0) in vec3 position;
layout(location=2) in vec2 texCoord;
layout(location=0) out vec2 uv;
void main(){
    gl_Position=transform*vec4(position,1.);
    // Store increasing light-space Y in increasing shadow texture rows.
    gl_Position.y=-gl_Position.y;
    uv=vec2(reverseU ? 1.-texCoord.x : texCoord.x,texCoord.y)+slide;
}
