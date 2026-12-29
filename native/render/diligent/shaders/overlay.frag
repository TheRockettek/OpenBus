#version 450
#extension GL_GOOGLE_include_directive : require
#include "overlay.glsl"
layout(binding=2) uniform sampler2D image;
layout(location=0) in vec2 uv;
layout(location=1) flat in OverlayStyle style;
layout(location=0) out vec4 outputColor;
void main(){
    int mode=style.mode;
    if(mode==3) {
        ivec2 pixel=ivec2(gl_FragCoord.xy);
        pixel.y=textureSize(image,0).y-1-pixel.y;
        outputColor=texelFetch(image,pixel,0);
        return;
    }
    vec4 color=style.tint;
    if(mode!=0){
        vec4 c=texture(image,uv);
        if(mode==2) c.rgb=pow(c.rgb,vec3(1./2.2));
        color*=c;
    }
    float radius=style.radius;
    if(radius>0.0){
        vec2 extent=style.extent;
        vec2 edge=abs(uv-.5)*extent-.5*extent+radius;
        float d=length(max(edge,0.))+min(max(edge.x,edge.y),0.)-radius;
        color.a*=1.-smoothstep(-.9,.1,d);
    }
    outputColor=color;
}
