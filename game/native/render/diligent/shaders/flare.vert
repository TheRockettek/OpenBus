#version 450
#extension GL_GOOGLE_include_directive : require
#include "flare.glsl"
layout(location=0) out vec2 texCoord;
void main() {
    vec2 p=2.*vec2(gl_VertexIndex & 1,gl_VertexIndex >> 1)-1.;
    texCoord=p;
    gl_Position=vp*vec4(center+rightAxis*p.x+upAxis*p.y,1.);
    gl_Position.y=-gl_Position.y;
}
