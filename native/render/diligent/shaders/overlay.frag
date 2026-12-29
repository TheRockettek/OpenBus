#version 450
#extension GL_GOOGLE_include_directive : require
#include "overlay.glsl"
layout(binding=2) uniform sampler2D image;
layout(location=0) in vec2 uv;
layout(location=1) flat in OverlayStyle style;
layout(location=0) out vec4 outputColor;
// Smooth high-contrast stair steps along the local edge tangent. The
// contrast gate preserves flat areas and the output retains the source alpha.
float luminance(vec3 color) {
    return dot(color,vec3(.2126,.7152,.0722));
}
vec4 smoothEdge(vec2 position) {
    vec2 texel=1./vec2(textureSize(image,0));
    vec4 center=texture(image,position);
    float c=luminance(center.rgb);
    float l=luminance(texture(image,position-vec2(texel.x,0.)).rgb);
    float r=luminance(texture(image,position+vec2(texel.x,0.)).rgb);
    float t=luminance(texture(image,position-vec2(0.,texel.y)).rgb);
    float b=luminance(texture(image,position+vec2(0.,texel.y)).rgb);
    float low=min(c,min(min(l,r),min(t,b)));
    float high=max(c,max(max(l,r),max(t,b)));
    float contrast=high-low;
    vec2 gradient=vec2(r-l,b-t);
    float magnitude=max(abs(gradient.x),abs(gradient.y));
    if(contrast<max(.03125,.125*high) || magnitude<.0001)
        return center;
    vec2 tangent=vec2(-gradient.y,gradient.x)*texel/magnitude;
    vec3 neighbours=.5*(texture(image,position+tangent*.75).rgb+
                         texture(image,position-tangent*.75).rgb);
    return vec4(mix(center.rgb,neighbours,.5*clamp(contrast*2.,0.,1.)),center.a);
}
void main(){
    int mode=style.mode;
    if(mode==3) {
        ivec2 pixel=ivec2(gl_FragCoord.xy);
        pixel.y=textureSize(image,0).y-1-pixel.y;
        outputColor=texelFetch(image,pixel,0);
        return;
    }
    if(mode==8) {
        outputColor=texelFetch(image,ivec2(gl_FragCoord.xy),0);
        return;
    }
    if(mode==7) {
        ivec2 pixel=clamp(ivec2(gl_FragCoord.xy/style.extent*vec2(textureSize(image,0))),ivec2(0),textureSize(image,0)-1);
        vec4 motion=texelFetch(image,pixel,0);
        outputColor=motion.a>.5 ? vec4(clamp(vec2(.5)+motion.xy/64.,0.,1.),.5,1.) : vec4(.15,.05,.2,1.);
        return;
    }
    if(mode==5 || mode==6) {
        vec2 position=gl_FragCoord.xy/style.extent;
        position.y=1.-position.y;
        outputColor=mode==6 ? smoothEdge(position) : texture(image,position);
        return;
    }
    vec4 color=style.tint;
    if(mode!=0){
        vec4 c=texture(image,uv);
        if(mode==2) c.rgb=pow(c.rgb,vec3(1./2.2));
        color*=c;
    }
    float radius=style.radius;
    if(radius>0.0){
        vec2 extent=style.extent;
        vec2 edge=abs(uv-.5)*extent-.5*extent+radius;
        float d=length(max(edge,0.))+min(max(edge.x,edge.y),0.)-radius;
        color.a*=1.-smoothstep(-.9,.1,d);
    }
    outputColor=color;
}
