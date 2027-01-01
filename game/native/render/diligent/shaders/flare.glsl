layout(std140, binding=0) uniform Params {
    mat4 vp;
    vec3 center;
    vec3 rightAxis;
    vec3 upAxis;
    vec3 light; bool star;
};
