#version 450
#extension GL_GOOGLE_include_directive : require
#include "weather.glsl"
layout(binding=2) uniform sampler2D sprite;
layout(location=0) in vec2 uv;
layout(location=1) in float opacity;
layout(location=0) out vec4 color;
void main(){
    if(hasSprite) {
        vec4 texel=texture(sprite,uv*vec2(.5,-.5)+.5);
        color=vec4(pow(max(vec3(0),texel.rgb),vec3(1./2.2)),opacity*texel.a);
    } else {
        float weight=1.-smoothstep(.23,1.,length(uv));
        color=vec4(vec3(snow?1.:.6),opacity*weight*(snow?.98:.4));
    }
}
