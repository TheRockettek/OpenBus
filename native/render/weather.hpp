#pragma once

namespace openbus::render::shaders {
// Depth-tested radiance billboards. Emission for lamps is separate from
// their projected light, so a lens can be seen from the correct angle only.
inline constexpr auto flare_v=R"glsl(#version 330 core
out vec2 texCoord;
uniform vec3 center, rightAxis, upAxis;
uniform mat4 vp;
void main() {
    vec2 p=2.*vec2(gl_VertexID & 1,gl_VertexID >> 1)-1.;
    texCoord=p;
    gl_Position=vp*vec4(center+rightAxis*p.x+upAxis*p.y,1.);
}
)glsl";
inline constexpr auto flare_f=R"glsl(#version 330 core
in vec2 texCoord;
out vec4 color;
uniform vec3 light;
uniform bool star;
void main(){
    float r=length(texCoord);
    float falloff=.32*pow(max(1.-r,0.),3.)+1.-smoothstep(.06,.22,r);
    if(star) falloff+=.3*(1.-smoothstep(0.,.035,min(abs(texCoord.x),abs(texCoord.y))))*max(1.-r,0.);
    color=vec4(light*falloff,1);
}
)glsl";

// Instances are already sorted by depth in the current view. Fog uses the
// same squared exponential as the mesh pass. The radial edge is analytic.
inline constexpr auto particle_v=R"glsl(#version 330 core
layout(location=0) in vec4 centerRadius;
layout(location=1) in vec4 colorAlpha;
layout(location=2) in vec2 angleAspect;
uniform vec3 eye, rightAxis, upAxis, horizon;
uniform float fog;
uniform mat4 vp;
out vec2 uv;
out vec4 shade;
void main(){
    vec2 p=2.*vec2(gl_VertexID & 1,gl_VertexID >> 1)-1.;
    uv=p;
    float c=cos(angleAspect.x),s=sin(angleAspect.x);
    p=mat2(c,s,-s,c)*vec2(p.x*angleAspect.y,p.y)*centerRadius.w;
    vec3 pos=centerRadius.xyz+rightAxis*p.x+upAxis*p.y;
    gl_Position=vp*vec4(pos,1.);
    float d=length(centerRadius.xyz-eye);
    float air=exp(-d*d*fog*fog);
    float fade=smoothstep(.04,.21,d);
    vec3 rgb=mix(horizon,colorAlpha.rgb,air);
    shade=vec4(pow(max(vec3(0),rgb),vec3(1./2.2)),colorAlpha.a*fade*air);
}
)glsl";
inline constexpr auto particle_f=R"glsl(#version 330 core
in vec2 uv;
in vec4 shade;
out vec4 color;
void main(){
    float edge=1.-smoothstep(0.,1.,dot(uv,uv));
    color=vec4(shade.rgb,shade.a*edge*edge);
}
)glsl";

// The same particle IDs fall in world space in all views. Wrap the cloud
// around the observer and reject particles inside the vehicle's local box.
inline constexpr auto weather_v=R"glsl(#version 330 core
uniform vec3 eye,vehicleCenter,vehicleSize,vehicleForward,wind;
uniform bool snow;
uniform float seconds,light,aspect,amount;
uniform mat4 vp;
out vec2 uv;
out float opacity;
float hash(float a){
    vec3 p=fract(vec3(a)*vec3(.1031,.11369,.13787));
    p+=dot(p,p.yzx+19.19);
    return fract((p.x+p.y)*p.z);
}
void main() {
    float id=float(gl_InstanceID);
    vec3 rand=vec3(hash(id+132.),hash(id+697.),hash(id+912.));
    vec3 box=vec3(33.,17.,33.);
    // TWeather uses the same mean velocity as the vehicle glass script.
    float fall=snow?1.1111112:2.+3.*amount;
    float tick=mod(seconds,1024.);
    vec3 center=box*rand+tick*vec3(wind.x,-fall*(.9+.2*rand.z),wind.z);
    if(snow) center.xz+=vec2(sin(tick+id),cos(tick*1.7+id))*.38;
    vec3 p=eye+mod(center-eye+.5*box,box)-.5*box;
    vec2 corner=2.*vec2(gl_VertexID & 1,gl_VertexID >> 1)-1.;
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
    gl_Position.xy+=vec2(corner.x/aspect,corner.y)*(snow?.05:.01);
}
)glsl";
inline constexpr auto weather_f=R"glsl(#version 330 core
in vec2 uv;
in float opacity;
out vec4 color;
uniform bool snow,hasSprite;
uniform sampler2D sprite;
void main(){
    if(hasSprite) {
        vec4 texel=texture(sprite,uv*vec2(.5,-.5)+.5);
        color=vec4(pow(max(vec3(0),texel.rgb),vec3(1./2.2)),opacity*texel.a);
    } else {
        float weight=1.-smoothstep(.23,1.,length(uv));
        color=vec4(vec3(snow?1.:.6),opacity*weight*(snow?.98:.4));
    }
}
)glsl";
} // namespace openbus::render::shaders
