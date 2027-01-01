#version 450
#extension GL_GOOGLE_include_directive : require
#include "weather.glsl"
layout(location=0) out vec2 uv;
layout(location=1) out float opacity;
float hash(float a){
    vec3 p=fract(vec3(a)*vec3(.1031,.11369,.13787));
    p+=dot(p,p.yzx+19.19);
    return fract((p.x+p.y)*p.z);
}
void main() {
    float id=float(gl_InstanceIndex);
    vec3 rand=vec3(hash(id+132.),hash(id+697.),hash(id+912.));
    vec3 box=vec3(33.,17.,33.);
    // TWeather uses the same mean velocity as the vehicle glass script.
    float fall=snow?1.1111112:2.+3.*amount;
    float tick=mod(seconds,1024.);
    vec3 center=box*rand+tick*vec3(wind.x,-fall*(.9+.2*rand.z),wind.z);
#ifdef OPENBUS_ENHANCED
    if(snow) {
        center.xz+=vec2(sin(tick+id),cos(tick*1.7+id))*.38;
        if(snowEffect>0.)
            center.xz+=snowEffect*vec2(sin(tick*.9+rand.x*23.),cos(tick*.64+rand.y*19.))*(.5+rand.z);
    }
#else
    if(snow) center.xz+=vec2(sin(tick+id),cos(tick*1.7+id))*.38;
#endif
    vec3 p=eye+mod(center-eye+.5*box,box)-.5*box;
    vec2 corner=2.*vec2(gl_VertexIndex & 1,gl_VertexIndex >> 1)-1.;
    uv=corner;
    float d=length(eye-p);
    vec3 local=p-vehicleCenter;
    vec2 dir=vehicleForward.xz;
    vec2 across=vec2(dir.y,-dir.x);
    vec3 offset=abs(vec3(dot(local.xz,across),local.y,dot(local.xz,dir)));
    bool inside=all(lessThan(offset,vehicleSize));
    opacity=inside?0.:(1.-smoothstep(9.,16.,d))*smoothstep(.35,1.7,d)*light;
    gl_Position=vp*vec4(p,1.);
    // TPartikel.Render scales each square by startSize / viewDepth
    // in projected coordinates. Clip-space W supplies that division.
#ifdef OPENBUS_ENHANCED
    float size=snow?.05:.01;
    if(snow && snowEffect>0.) {
        size*=mix(1.,snowSize*(.45+1.1*rand.x),snowEffect);
        float angle=tick*(.45+rand.y)+rand.z*6.283185;
        corner=mat2(cos(angle),sin(angle),-sin(angle),cos(angle))*corner;
    }
    gl_Position.xy+=vec2(corner.x/aspect,corner.y)*size;
#else
    gl_Position.xy+=vec2(corner.x/aspect,corner.y)*(snow?.05:.01);
#endif
    gl_Position.y=-gl_Position.y;
}
