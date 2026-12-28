layout(std140, binding=0) uniform Params {
    mat4 transform;
    vec2 slide; float repeatScale; float opacity;
    bool cutout; bool reverseU; bool useAlphaMap; bool useCoverage;
    float alphaReference; bool useBorder;
    vec4 border;
};
