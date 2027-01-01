#version 450
layout(std140, binding=0) uniform Params { vec4 transform; };
layout(location=0) in vec2 position;
layout(location=1) in vec2 texcoord;
layout(location=2) in vec4 color;
layout(location=0) out vec2 uv;
layout(location=1) out vec4 tint;
layout(location=2) flat out float encode;
void main() {
    gl_Position=vec4(position*transform.xy+vec2(-1.,1.),0.,1.);
    uv=texcoord;
    tint=color;
    encode=transform.z;
}
