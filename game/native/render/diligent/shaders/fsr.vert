#version 450
void main() {
    vec2 position=vec2(gl_VertexIndex & 1,gl_VertexIndex >> 1);
    gl_Position=vec4(position*2.-1.,0.,1.);
}
