#version 450
layout(location=0) in vec2 uv;
layout(location=1) in vec4 shade;
layout(location=0) out vec4 color;
void main(){
    float edge=1.-smoothstep(0.,1.,dot(uv,uv));
    color=vec4(shade.rgb,shade.a*edge*edge);
}
