layout(std140, binding=0) uniform Params {
    mat4 vp;
    vec3 eye; float seconds;
    vec3 vehicleCenter; float light;
    vec3 vehicleSize; float aspect;
    vec3 vehicleForward; float amount;
    vec3 wind; bool snow;
    bool hasSprite;
    float snowEffect; float snowSize;
};
