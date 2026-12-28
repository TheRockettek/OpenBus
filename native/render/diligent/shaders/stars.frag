#version 450
layout(location=0) in vec3 tint;
layout(location=1) in vec2 offset;
layout(location=0) out vec4 color;
void main() {
    color = vec4(tint * exp(-1.35 * dot(offset, offset)), 1.);
}
