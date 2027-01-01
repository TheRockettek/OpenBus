#version 450
#extension GL_GOOGLE_include_directive : require
#include "surface.glsl"
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec2 texCoord;
layout(location=0) out vec3 P;
layout(location=1) out vec3 N;
layout(location=2) out vec3 lightSpace;
layout(location=3) out vec2 uv;

// Use the same accumulation order in both transforms. Rounding each
// product separately can change depth ties on thin decals and road seams.
vec4 transformPosition(mat4 m, vec4 v) {
    vec4 p=m[0]*v.x;
    p=fma(m[1],vec4(v.y),p);
    p=fma(m[2],vec4(v.z),p);
    return fma(m[3],vec4(v.w),p);
}

void main(){
#ifdef OPENBUS_TEXTURE_SLOTS
    packetIndex=gl_InstanceIndex;
    mat4 world=params.objectTransform;
    // Round the translation before transforming vertices as in the CPU
    // path. Preserve sub-millimetre depth ties at large map coordinates.
    precise vec3 relativeOrigin=world[3].xyz-cameraOrigin;
    world[3].xyz=relativeOrigin;
#else
    mat4 world=params.transforms[gl_InstanceIndex];
#endif
    vec4 w=transformPosition(world,vec4(position,1.));
    P=w.xyz;
    N=transpose(inverse(mat3(world)))*normal;
    uv=vec2((params.layers & 2048)!=0 ? 1.-texCoord.x : texCoord.x,texCoord.y)+params.slide;
    lightSpace=(lightVP*w).xyz;
    lightSpace.xy=lightSpace.xy*.5+.5;
    gl_Position=transformPosition(vp,w);
    gl_Position.y=-gl_Position.y;
}
