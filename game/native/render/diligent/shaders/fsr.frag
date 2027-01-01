#version 450
#extension GL_GOOGLE_include_directive : require
// Wrap AMD's unmodified FSR1 EASU and RCAS functions for display-space Vulkan targets.
#define A_GPU 1
#define A_GLSL 1
#include "fsr1/ffx_a.glsl"
layout(std140,binding=0) uniform Params { ivec4 settings; };
layout(binding=2) uniform sampler2D image;
layout(location=0) out vec4 outputColor;
#define FSR_EASU_F 1
#define FSR_RCAS_F 1
AF4 FsrEasuRF(AF2 p) { return textureGather(image,p,0); }
AF4 FsrEasuGF(AF2 p) { return textureGather(image,p,1); }
AF4 FsrEasuBF(AF2 p) { return textureGather(image,p,2); }
AF4 FsrRcasLoadF(ASU2 p) { return texelFetch(image,clamp(p,ivec2(0),textureSize(image,0)-1),0); }
void FsrRcasInputF(inout AF1 r,inout AF1 g,inout AF1 b) {}
#include "fsr1/ffx_fsr1.glsl"
void main() {
    ivec2 pixel=ivec2(gl_FragCoord.xy);
    vec3 c;
    if(settings.z==0) {
        // World rows are upward; write a top-left intermediate for RCAS and UI.
        pixel.y=settings.y-1-pixel.y;
        vec2 size=vec2(textureSize(image,0));
        uvec4 con0,con1,con2,con3;
        FsrEasuCon(con0,con1,con2,con3,size.x,size.y,size.x,size.y,
                   float(settings.x),float(settings.y));
        FsrEasuF(c,uvec2(pixel),con0,con1,con2,con3);
    } else {
        uvec4 con;
        FsrRcasCon(con,.5);
        FsrRcasF(c.r,c.g,c.b,uvec2(pixel),con);
    }
    outputColor=vec4(c,1.);
}
