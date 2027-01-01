#version 450
#extension GL_GOOGLE_include_directive : require
#include "overlay.glsl"
layout(location=0) in vec2 origin;
layout(location=1) in vec2 u;
layout(location=2) in vec2 v;
layout(location=3) in vec2 viewport;
layout(location=4) in vec4 tint;
layout(location=5) in vec2 extent;
layout(location=6) in float radius;
layout(location=7) in int mode;
layout(location=8) in vec4 panini;
layout(location=0) out vec2 uv;
layout(location=1) flat out OverlayStyle style;
void main(){
    style=OverlayStyle(tint,extent,radius,mode,panini);
    uv=vec2(gl_VertexIndex & 1,gl_VertexIndex >> 1);
    vec2 p=origin+uv.x*u+uv.y*v;
    if(mode==4){
        // Rotate the source window, leaving the tile rectangle axis-aligned.
        // The UV basis spans the width. Preserve metres per pixel vertically.
        vec2 delta=(uv-.5)*vec2(1.,extent.y/max(extent.x,.0001));
        uv=tint.xy + mat2(tint.zw,vec2(-tint.w,tint.z))*delta;
        style.tint=vec4(1.);
        style.mode=1;
    }
    gl_Position=vec4(2.*p/viewport*vec2(1.,-1.)+vec2(-1.,1.),0.,1.);
}
