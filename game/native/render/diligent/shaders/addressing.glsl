// Vulkan's core border colors cannot express arbitrary authored RGBA.
// Use a clamped sample and blend the border taps at both mip levels.
float insideWeight(sampler2D image, vec2 edge, int level) {
    vec2 taps = clamp(edge * vec2(textureSize(image, level)) + .5, 0., 1.);
    return taps.x * taps.y;
}
vec4 materialSample(sampler2D image, vec2 coord) {
    vec4 value = texture(image, coord);
    if (!params.useBorder) return value;
    vec2 edge = min(coord, 1. - coord);
    float lod = clamp(textureQueryLod(image, coord).x, 0., float(textureQueryLevels(image)-1));
    float w = mix(insideWeight(image, edge, int(lod)), insideWeight(image, edge, int(ceil(lod))), fract(lod));
    return mix(params.border, value, w);
}
