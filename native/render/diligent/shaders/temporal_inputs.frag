#version 450
layout(std140,binding=0) uniform Params { ivec4 size; };
layout(binding=2) uniform sampler2D worldImage;
layout(binding=3) uniform sampler2D motionImage;
layout(location=0) out vec4 color;
layout(location=1) out vec2 velocity;
layout(location=2) out float depth;
layout(location=3) out float bias;
void main(){
    ivec2 p=ivec2(gl_FragCoord.xy);
    vec4 m=texelFetch(motionImage,p,0);
    color=texelFetch(worldImage,ivec2(p.x,size.y-1-p.y),0);
    velocity=m.xy;
    depth=m.z;
    bias=1.-m.a;
}
