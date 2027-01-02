#version 450
#extension GL_GOOGLE_include_directive : require
#include "overlay.glsl"
layout(binding=2) uniform sampler2D image;
#ifdef OPENBUS_ENHANCED
layout(binding=3) uniform sampler2D exposureImage;
#endif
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
#ifdef OPENBUS_ENHANCED
// The world target stores extended display-encoded radiance. Work in
// linear light for diffusion and tone mapping, before native UI composition.
vec3 linearSample(vec2 position) {
    return pow(max(texture(image,position).rgb,vec3(0.)),vec3(2.2));
}
vec3 highlight(vec2 position,float threshold) {
    vec3 light=linearSample(position);
    float peak=max(light.r,max(light.g,light.b));
    return light*max(peak-threshold,0.)/max(peak,.0001);
}
vec3 filmic(vec3 light) {
    return clamp((light*(2.51*light+.03))/(light*(2.43*light+.59)+.14),0.,1.);
}
vec4 resolveEffects(vec2 position) {
    vec3 light=linearSample(position);
    if(style.tint.x>0.) {
        vec2 r=style.tint.z/vec2(textureSize(image,0));
        vec3 glow=vec3(0.);
        for(int i=0;i<8;++i) {
            float angle=float(i)*.78539816;
            vec2 offset=vec2(cos(angle),sin(angle))*r;
            glow+=highlight(position+offset*.5,style.tint.y)*.075;
            glow+=highlight(position+offset,style.tint.y)*.05;
        }
        light+=glow*style.tint.x;
    }
    int flags=int(style.tint.w);
    if((flags&2)!=0) light*=exp2(texelFetch(exposureImage,ivec2(0),0).r);
    if((flags&1)!=0) light=filmic(light*style.radius);
    return vec4(pow(max(light,vec3(0.)),vec3(1./2.2)),1.);
}
#endif
// Inverse Panini sampling in top-left normalized coordinates. The CPU
// provides the same edge-fit and horizontal tangent used by cab picking.
vec2 worldPosition() {
    vec2 position=gl_FragCoord.xy/style.extent;
    float d=style.panini.x;
    if(d>0.) {
        vec2 ndc=position*2.-1.;
        float q=ndc.x*style.panini.z*style.panini.y/(1.+d);
        float q2=q*q;
        float cosine=(sqrt(1.+(1.-d*d)*q2)-d*q2)/(1.+q2);
        // Uncropped photo lenses may expose areas beyond the source.
        if(style.mode==10 && cosine<=0.) return vec2(-1.);
        float scale=style.panini.z*(d+cosine)/((1.+d)*cosine);
        vec2 inverseScale=vec2(scale,scale/mix(1.,scale,style.panini.w));
        position=ndc*inverseScale*.5+.5;
        if(style.mode!=10) position=clamp(position,vec2(0.),vec2(1.));
    }
    return position;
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
        outputColor=style.panini.x>0. ? texture(image,worldPosition()) : texelFetch(image,ivec2(gl_FragCoord.xy),0);
        return;
    }
    if(mode==7) {
        ivec2 pixel=clamp(ivec2(gl_FragCoord.xy/style.extent*vec2(textureSize(image,0))),ivec2(0),textureSize(image,0)-1);
        vec4 motion=texelFetch(image,pixel,0);
        outputColor=motion.a>.5 ? vec4(clamp(vec2(.5)+motion.xy/64.,0.,1.),.5,1.) : vec4(.15,.05,.2,1.);
        return;
    }
#ifdef OPENBUS_ENHANCED
    if(mode==9 || mode==10) {
        vec2 position=worldPosition();
        if(mode==10 && any(greaterThan(abs(position-.5),vec2(.50001)))) {
            outputColor=vec4(0.,0.,0.,1.);
            return;
        }
        if(mode==9) position.y=1.-position.y;
        outputColor=style.tint.x==0. && style.tint.w==0. ?
            vec4(texture(image,position).rgb,1.):resolveEffects(position);
        return;
    }
#endif
    if(mode==5 || mode==6) {
        vec2 position=worldPosition();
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
