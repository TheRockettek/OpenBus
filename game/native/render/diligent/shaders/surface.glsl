// std140 counterparts of SurfaceParams and Lighting in constants.hpp.
#ifdef OPENBUS_TEXTURE_SLOTS
struct PacketData {
#else
layout(std140, binding=0) uniform Params {
#endif
    vec4 diffuse;
    vec3 specular; float power;
    vec3 emissive; float reflection;
    vec4 groundRegion; // owner origin X Z, inverse tile width, twilight
    vec2 slide; vec2 repeats;
    float bump; float alphaReference; int layers; bool cutout;
    bool blending; bool twoSided; bool receiveLamp; bool receiveMap;
    bool ground; bool useBorder;
    float sizeFade; float reservedFade;
    vec4 border;
#ifdef OPENBUS_TEXTURE_SLOTS
    mat4 objectTransform;
    uint maps[16];
};
#ifdef OPENBUS_DRAW_ASSEMBLY
layout(std430, binding=2) readonly buffer Packets { PacketData packets[]; };
#else
#include "packets.glsl"
#endif
#else
    mat4 transforms[32];
} params;
#endif

layout(std140, binding=1) uniform Lighting {
    mat4 vp, lightVP;
    vec3 sun; float fog;
    vec3 sunlight; float wet;
    vec3 ambient; float headlights;
    vec3 overhead; float lampRange;
    vec3 horizon; float lampInner;
    vec3 lampPosition; float lampOuter;
    vec3 lampDirection; bool displayLighting;
    vec3 lampColor; bool shadows;
    int lightCount; int contactCount;
    vec4 lightPosition[20], lightColor[20];
    vec4 contactCenter[32], contactShape[32], contactStrength[32];
    vec3 cameraOrigin;
    vec4 enhancement;
    float fogGround; float cascadeScale;
};
