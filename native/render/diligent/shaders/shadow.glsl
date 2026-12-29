#ifdef OPENBUS_TEXTURE_SLOTS
struct PacketData {
#else
layout(std140, binding=0) uniform Params {
#endif
    mat4 transform;
    vec2 slide; float repeatScale; float opacity;
    bool cutout; bool reverseU; bool useAlphaMap; bool useCoverage;
    float alphaReference; bool useBorder;
    vec4 border;
#ifdef OPENBUS_TEXTURE_SLOTS
    uint maps[4];
};
#include "packets.glsl"
#else
} params;
#endif
