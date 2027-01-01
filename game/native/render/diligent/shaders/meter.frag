#version 450
layout(std140,binding=0) uniform Params { vec4 controls; };
layout(binding=2) uniform sampler2D worldImage;
layout(binding=3) uniform sampler2D previousMeter;
layout(location=0) out vec4 result;
void main() {
    // Uniform 8x8 log-luminance metering resists isolated highlights.
    float sum=0.;
    for(int y=0;y<8;++y) for(int x=0;x<8;++x) {
        vec2 uv=(vec2(x,y)+.5)/8.;
        vec3 light=pow(max(texture(worldImage,uv).rgb,vec3(0.)),vec3(2.2));
        sum+=log2(max(.001,dot(light,vec3(.2126,.7152,.0722))));
    }
    float target=clamp(log2(.18)-sum/64.,-3.,3.)*controls.x;
    float prior=texelFetch(previousMeter,ivec2(0),0).r;
    float ev=controls.z>0. ? mix(prior,target,controls.y):target;
    result=vec4(ev,0.,0.,1.);
}
