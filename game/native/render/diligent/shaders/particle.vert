#version 450
// Instances are sorted back to front in the current camera's view.
layout(std140, binding=0) uniform Params {
    mat4 vp;
    vec3 eye; float fog;
    vec3 rightAxis;
    vec3 upAxis;
    vec3 horizon;
};
layout(location=0) in vec4 centerRadius;
layout(location=1) in vec4 colorAlpha;
layout(location=2) in vec2 angleAspect;
layout(location=0) out vec2 uv;
layout(location=1) out vec4 shade;
void main(){
    vec2 p=2.*vec2(gl_VertexIndex & 1,gl_VertexIndex >> 1)-1.;
    uv=p;
    float c=cos(angleAspect.x),s=sin(angleAspect.x);
    p=mat2(c,s,-s,c)*vec2(p.x*angleAspect.y,p.y)*centerRadius.w;
    vec3 pos=centerRadius.xyz+rightAxis*p.x+upAxis*p.y;
    gl_Position=vp*vec4(pos,1.);
    float d=length(centerRadius.xyz-eye);
    float air=exp(-d*d*fog*fog);
    float fade=smoothstep(.04,.21,d);
    vec3 rgb=mix(horizon,colorAlpha.rgb,air);
    shade=vec4(pow(max(vec3(0),rgb),vec3(1./2.2)),colorAlpha.a*fade*air);
    gl_Position.y=-gl_Position.y;
}
