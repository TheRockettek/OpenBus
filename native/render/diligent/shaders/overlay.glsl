layout(std140, binding=0) uniform Params {
    vec2 origin, u, v, viewport;
    vec4 tint;
    vec2 extent; float radius; int mode;
};
