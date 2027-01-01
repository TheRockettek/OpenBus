#version 450
layout(std140,binding=0) uniform Params { ivec4 size; };
layout(binding=2) uniform sampler2D worldImage;
layout(binding=3) uniform sampler2D motionImage;
layout(binding=4) uniform sampler2D beforeEffects;
layout(location=0) out vec4 color;
layout(location=1) out vec2 velocity;
layout(location=2) out float depth;
layout(location=3) out float bias;
layout(location=4) out vec2 generationVelocity;
void main(){
    ivec2 p=ivec2(gl_FragCoord.xy);
    vec4 m=texelFetch(motionImage,p,0);
    ivec2 worldPixel=ivec2(p.x,size.y-1-p.y);
    color=texelFetch(worldImage,worldPixel,0);
    vec3 effect=abs(color.rgb-texelFetch(beforeEffects,worldPixel,0).rgb);
    bool valid=m.a>.5 && max(effect.r,max(effect.g,effect.b))<.02;
    velocity=valid?m.xy:vec2(0.);
    depth=m.z;
    bias=valid?0.:1.;
    generationVelocity=valid?m.xy:vec2(-32768.);
}
