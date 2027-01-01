layout(std140,binding=0) uniform Params {
    mat4 currentVP, previousVP, currentWorld, previousWorld;
    vec2 extent, slide;
    float repeatScale, opacity, alphaReference;
    bool cutout, reverseU, useAlphaMap, useCoverage, useBorder;
    vec4 border;
    bool valid, transparent, blended; int reservedFlags;
    vec2 jitter;
    float sizeFade; float reservedFade;
} params;
