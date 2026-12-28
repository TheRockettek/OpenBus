#version 450
layout(location=0) in vec3 direction;
layout(location=1) in vec3 luminosity;
layout(location=2) in float diameter;
layout(std140, binding=0) uniform Params {
    mat4 equatorToClip;
    vec2 viewport; float scale;
};
layout(location=0) out vec3 tint;
layout(location=1) out vec2 offset;
void main() {
    // Quads retain subpixel diameters without requiring Vulkan largePoints.
    vec4 p = equatorToClip * vec4(direction, 0.);
    offset = 2. * vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1) - 1.;
    gl_Position = vec4(p.xy + offset * max(1., diameter * scale) * p.w / viewport, 0., p.w);
    tint = luminosity * min(1., .6 + .4 * diameter);
    gl_Position.y=-gl_Position.y;
}
