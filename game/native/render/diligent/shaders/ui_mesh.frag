#version 450
layout(binding=2) uniform sampler2D image;
layout(location=0) in vec2 uv;
layout(location=1) in vec4 tint;
layout(location=2) flat in float encode;
layout(location=0) out vec4 outputColor;
void main() {
    vec4 sampleColor=texture(image,uv);
    if(encode>0.) sampleColor.rgb=pow(sampleColor.rgb,vec3(1./2.2));
    outputColor=tint*sampleColor;
}
