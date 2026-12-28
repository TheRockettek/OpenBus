#version 450
#extension GL_GOOGLE_include_directive : require
#include "overlay.glsl"
layout(location=0) out vec2 uv;
void main(){
    uv=vec2(gl_VertexIndex & 1,gl_VertexIndex >> 1);
    vec2 p=origin+uv.x*u+uv.y*v;
    gl_Position=vec4(2.*p/viewport*vec2(1.,-1.)+vec2(-1.,1.),0.,1.);
}
