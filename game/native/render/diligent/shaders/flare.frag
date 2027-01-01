#version 450
#extension GL_GOOGLE_include_directive : require
#include "flare.glsl"
layout(location=0) in vec2 texCoord;
layout(location=0) out vec4 color;
void main(){
    float r=length(texCoord);
    float falloff=.32*pow(max(1.-r,0.),3.)+1.-smoothstep(.06,.22,r);
    if(star) falloff+=.3*(1.-smoothstep(0.,.035,min(abs(texCoord.x),abs(texCoord.y))))*max(1.-r,0.);
    color=vec4(light*falloff,1);
}
