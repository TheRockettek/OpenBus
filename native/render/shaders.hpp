#pragma once

namespace openbus::render::shaders {

inline constexpr auto sky_v=R"glsl(#version 330 core
out vec2 position;
void main(){
    position = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2) * 2.0 - 1.0;
    gl_Position = vec4(position, 1.0, 1.0);
}
)glsl";

inline constexpr auto stars_v=R"glsl(#version 330 core
layout(location=0) in vec3 direction;
layout(location=1) in vec3 luminosity;
layout(location=2) in float diameter;
uniform mat4 equatorToClip;
uniform float scale;
out vec3 tint;
void main(){
    vec4 p=equatorToClip*vec4(direction,0.);
    gl_Position=vec4(p.xy,0.,p.w);
    gl_PointSize=max(1.,diameter*scale);
    tint=luminosity*min(1.,.6+.4*diameter);
}
)glsl";
inline constexpr auto stars_f=R"glsl(#version 330 core
in vec3 tint;
out vec4 color;
void main(){
    vec2 p=gl_PointCoord*2.-1.;
    color=vec4(tint*exp(-1.35*dot(p,p)),1.);
}
)glsl";

inline constexpr auto sky_f=R"glsl(#version 330 core
in vec2 position;
out vec4 color;
uniform vec3 forward, rightAxis, upAxis, zenith, horizon, sunlight, sun;
uniform float overcast, seconds, skyBlend, skyExposure, starlight, moonlight;
uniform sampler2D skyBase, skyOverlay, sunMap, moonMap;
uniform bool hasSky,hasSun,hasClouds,solidCloud;
uniform sampler2D cloudMap;
uniform vec3 cloudOrigin;
uniform vec3 moon;
uniform mat4 moonToWorld;
const float pi=3.14159265;
float hash(vec2 p) {
    vec3 q = fract(vec3(p.xyx)*vec3(.1031,.1030,.0973));
    q += dot(q,q.yzx+33.33);
    return fract((q.x+q.y)*q.z);
}
float noise(vec2 p) {
    vec2 a = floor(p), t = smoothstep(0.,1.,fract(p));
    return mix(mix(hash(a),hash(a+vec2(1,0)),t.x),
               mix(hash(a+vec2(0,1)),hash(a+1.),t.x), t.y);
}
float clouds(vec2 p) {
    mat2 m=mat2(1.8,-0.9,0.9,1.8);
    float w=0.54, v=0.;
    for(int i=0;i<5;i++) {
        v+=w*noise(p);
        p=m*p;
        w*=.49;
    }
    return v;
}
void main() {
    vec3 v = normalize(forward + rightAxis*position.x + upAxis*position.y);
    float h = max(v.y,0.);
    float d = max(0.,dot(v,sun));
    vec3 sky=mix(horizon,zenith,pow(h,.51));
    if(hasSky) {
        // The warm part of the dusk panorama follows the solar azimuth.
        float u=.5+atan(v.x*sun.z-v.z*sun.x,dot(v.xz,sun.xz))/(2.*pi);
        float y=clamp(1.-asin(min(h,1.))*2./pi,.016,.984);
        vec2 uv=vec2(u,y);
        vec3 panorama=mix(textureLod(skyBase,uv,0.).rgb,textureLod(skyOverlay,uv,0.).rgb,skyBlend);
        // A clear night uses the supplied full panorama down to its
        // horizon. A procedural gradient would lift the black channels.
        float night=smoothstep(.0,.3,-sun.y);
        float weight=mix((.72-.51*overcast)*smoothstep(0.,.065,h),1.,night);
        sky=mix(sky,panorama*skyExposure,weight);
    }
    float transmission=starlight*smoothstep(.025,.25,h);
    float air=smoothstep(-.02,.025,v.y);
    float sunRadius=length(v-sun);
    if(sunRadius<.027) {
        float glow=hasSun?textureLod(sunMap,vec2(.5+sunRadius/.054,.5),0.).r:1.-smoothstep(.008,.013,sunRadius);
        sky+=sunlight*(4.*glow*air*(1.-smoothstep(.024,.027,sunRadius)));
        transmission*=1.-glow;
    }
    sky+=sunlight*(.13*pow(d,6.)+.34*pow(d,88.))*air;
    float moonRadius=length(v-moon)/.0156;
    if(moonRadius<1.08 && air>0.) {
        vec3 local=transpose(mat3(moonToWorld))*v;
        vec2 xy=local.xy/.0156;
        vec3 n=normalize(vec3(xy,sqrt(max(0.,1.-dot(xy,xy)))));
        vec2 uv=vec2(.5+atan(n.x,n.z)/(2.*pi),.5-asin(clamp(n.y,-1.,1.))/pi);
        vec3 albedo=textureLod(moonMap,uv,0.).rgb;
        float phase=smoothstep(-.015,.13,dot(mat3(moonToWorld)*n,sun));
        float cover=air*(1.-smoothstep(.94,1.07,moonRadius));
        sky+=cover*albedo*vec3(.83,.89,1.)*(.007+1.32*phase)*skyExposure;
        transmission*=1.-cover;
    }
    sky+=vec3(.027,.033,.06)*moonlight*air*pow(max(0.,dot(v,moon)),112.);
    if(h>.018 && overcast>.0){
        float c,opacity;
        vec3 tint=vec3(1.);
        if(hasClouds) {
            vec2 p=cloudOrigin.xz+v.xz*cloudOrigin.y/h;
            vec4 sheet=texture(cloudMap,p);
            c=dot(sheet.rgb,vec3(.2126,.7152,.0722));
            tint=mix(vec3(1.),sheet.rgb,.58);
            opacity=solidCloud?(.84+.16*c):sheet.a;
            opacity*=smoothstep(0.,.22,overcast);
        } else {
            vec2 p=v.xz/(.06+h)*2.2;
            p+=vec2(seconds*.0037,seconds*.001);
            c=clouds(p);
            opacity=smoothstep(.77-overcast*.57,.97-overcast*.6,c);
        }
        opacity*=smoothstep(.018,.16,h);
        vec3 vapor=(horizon*(.8+c*.18)+sunlight*(.21+.45*pow(d,8.)))*tint;
        sky=mix(sky,vapor,opacity);
        transmission*=1.-opacity;
    }
    vec3 value=max(vec3(0),sky);
    vec3 srgb=mix(1.055*pow(value,vec3(1./2.4))-.055,12.92*value,lessThanEqual(value,vec3(.0031308)));
    color=vec4(srgb,1.-transmission);
}
)glsl";

inline constexpr auto mesh_v=R"glsl(#version 330 core
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec2 texCoord;
uniform mat4 vp,world,lightVP;
uniform vec2 slide;
uniform int layers;
out vec3 P,N,lightSpace;
out vec2 uv;
void main(){
    vec4 w=world*vec4(position,1.);
    P=w.xyz;
    N=transpose(inverse(mat3(world)))*normal;
    uv=vec2((layers & 2048)!=0 ? 1.-texCoord.x : texCoord.x,texCoord.y)+slide;
    lightSpace=(lightVP*w).xyz*.5+.5;
    gl_Position=vp*w;
}
)glsl";

inline constexpr auto mesh_f=R"glsl(#version 330 core
in vec3 P,N,lightSpace;
in vec2 uv;
out vec4 color;
uniform sampler2D albedo, nightMap, lightMap, reflectMap, reflectMask, alphaMap, bumpMap;
uniform sampler2D lightMap1,lightMap2,lightMap3;
uniform sampler2DShadow shadowMap;
uniform sampler2D detailMap, coverage, groundMap;
uniform vec4 groundRegion;  // owner origin X Z, inverse tile width, twilight weight
uniform vec2 repeats;
uniform bool cutout;
uniform float alphaReference, power, fog, headlights, reflection, bump, wet;
uniform bool shadows, blending, twoSided, receiveLamp, receiveMap, ground;
uniform int contactCount;
uniform vec4 contactCenter[32], contactShape[32], contactStrength[32];
float contactTransmission(vec3 n) {
    if(!ground || n.y<=.2) return 1.;
    float occluded=0.;
    for(int i=0;i<contactCount;++i) {
        vec3 p=P-contactCenter[i].xyz;
        vec3 front=contactShape[i].xyz;
        float reach=contactCenter[i].w;
        if(dot(p,p)>contactStrength[i].y) continue;
        vec3 side=normalize(vec3(front.z,0.,-front.x));
        float elevation=abs(dot(p,cross(front,side)));
        float halfWidth=contactShape[i].w;
        vec2 outside=abs(vec2(dot(p,side),dot(p,front)))-vec2(halfWidth,reach);
        float edge=min(.48,halfWidth*.76);
        float dist=length(max(outside+edge,vec2(0.)))-edge;
        float shade=(1.-smoothstep(-edge,edge+.14,dist))*(1.-smoothstep(.18,.66,elevation));
        occluded=max(occluded,shade*contactStrength[i].x);
    }
    return 1.-occluded*smoothstep(.2,.8,n.y);
}
uniform int layers;
uniform vec4 diffuse;
uniform vec3 eye, sun, sunlight, ambient, overhead, horizon, specular, emissive;
uniform bool displayLighting;
uniform vec3 lampPosition, lampDirection, lampColor;
uniform float lampRange, lampInner, lampOuter;
uniform int lightCount;
uniform vec4 lightPosition[20],lightColor[20];
float occlusion(float cosine){
    vec3 l=lightSpace;
    float fade=smoothstep(.40,.49,max(abs(l.x-.5),abs(l.y-.5)));
    if(!shadows || fade>=1. || l.z<=0. || l.z>=1.) return 1.;
    l.z-=max(.000065,.00045*(1.-cosine));
    vec2 stepSize=1./vec2(textureSize(shadowMap,0));
    float value=0.;
    for(int i=-1;i<=1;i++) for(int j=-1;j<=1;j++)
        value+=texture(shadowMap, l+vec3(vec2(i,j)*stepSize,0.));
    return mix(value/9.,1.,fade);
}
void main() {
    vec2 t=uv*repeats.x;
    vec4 texel=texture(albedo,t);
    float alpha=diffuse.a*texel.a;
    // The explicit transparency map replaces albedo alpha. Several car
    // paints use the albedo channel solely for reflection strength.
    if((layers & 16)!=0) alpha=diffuse.a*texture(alphaMap,t).a;
    // Tile stage 3 selects the paint mask's alpha independently of both
    // RGB textures, including their unused or transparent alpha channels.
    if((layers & 64)!=0) alpha=diffuse.a*texture(coverage,uv).a;
    if(cutout ? alpha<=alphaReference : (blending && alpha<.003)) discard;
    vec3 n=dot(N,N)>.00001 ? normalize(N):vec3(0,1,0);
    vec3 V=eye-P;
    float distanceToEye=length(V);
    V/=max(distanceToEye,.0001);
    if(twoSided && dot(n,V)<0.) n=-n;
    if((layers & 32)!=0) {
        vec3 e1=dFdx(P),e2=dFdy(P);
        vec2 t1=dFdx(t),t2=dFdy(t);
        vec3 s=cross(e2,n)*t1.x+cross(n,e1)*t2.x;
        vec3 b=cross(e2,n)*t1.y+cross(n,e1)*t2.y;
        float m=inversesqrt(max(1.e-8,max(dot(s,s),dot(b,b))));
        vec3 perturb=texture(bumpMap,t).rgb*2.-1.;
        n=normalize(n+(perturb.x*s+perturb.y*b)*m*bump);
    }
    vec3 base=texel.rgb*diffuse.rgb;
    if((layers & 128)!=0) {
        // Recovered terrain stages 1 and 2 both use D3DTOP_MODULATE.
        base*=texture(detailMap,uv*repeats.y).rgb;
    }
    float incidence=max(dot(n,sun),0.);
    float shade=incidence>0. ? occlusion(incidence):1.;
    float transmission=contactTransmission(n);
    vec3 fill=(ambient*(displayLighting?1.:.76+.24*n.y)+overhead*max(n.y,0.))*transmission;
    vec3 direct=sunlight*(shade*incidence)*mix(.34,1.,transmission);
    vec3 lightDir=P-lampPosition;
    float r=length(lightDir);
    if(receiveLamp && headlights>0. && r<lampRange) {
        lightDir/=max(.03,r);
        float cone=smoothstep(lampOuter,lampInner,dot(lightDir,lampDirection))*
                   (1.-smoothstep(.04,.19,lightDir.y));
        float attenuation=(1.-smoothstep(.34,1.,r/lampRange))/(1.+.004*r*r);
        direct+=lampColor*headlights*cone*attenuation*(1.22+1.50*max(0.,-dot(n,lightDir)));
    }
    // Legacy terrain irradiance spans a three-tile square. The centre
    // third covers the owner. Junctions and splines can cross its seams.
    bool useGround=(layers & 1024)!=0;
    if(useGround) {
        vec2 tile=(P.xz-groundRegion.xy)*groundRegion.z;
        vec2 coord=vec2(tile.x+1.,2.-tile.y)/3.;
        useGround=all(greaterThanEqual(coord,vec2(0))) && all(lessThanEqual(coord,vec2(1)));
        coord+=.5/vec2(textureSize(groundMap,0));
        vec3 irradiance=texture(groundMap,coord).rgb;
        if(useGround) fill+=irradiance*groundRegion.w*(.35+.65*max(0.,n.y))*transmission;
    }
    for(int k=0;k<lightCount;++k) {
        if((!receiveMap || useGround) && lightColor[k].w>.5) continue;
        vec3 toward=lightPosition[k].xyz-P;
        float d2=dot(toward,toward);
        float reach=lightPosition[k].w;
        if(d2>=reach*reach) continue;
        float falloff=1.-sqrt(d2)/reach;
        float cosine=max(dot(n,toward*inversesqrt(max(d2,.0001))),0.);
        direct+=lightColor[k].rgb*(.35+.65*cosine)*falloff*falloff;
    }
    float shine=pow(max(0.,dot(n,normalize(V+sun))),clamp(power,2.,160.));
    // Fixed-function lights and the baked lamp map were multiplied into
    // display RGB. Convert the sum once before applying it to linear albedo.
    vec3 irradiance=fill+direct;
    // TMaterialMan 007fe81d. ADDSMOOTH combines each enabled map
    // with diffuse light in display space before albedo modulation.
    if((layers & (2|4096|8192|16384))!=0) {
        vec3 lit=clamp(irradiance,0.,1.);
        if(!displayLighting) lit=pow(lit,vec3(1./2.2));
        if((layers & 2)!=0) lit+=texture(lightMap,t).rgb*(1.-lit);
        if((layers & 4096)!=0) lit+=texture(lightMap1,t).rgb*(1.-lit);
        if((layers & 8192)!=0) lit+=texture(lightMap2,t).rgb*(1.-lit);
        if((layers & 16384)!=0) lit+=texture(lightMap3,t).rgb*(1.-lit);
        irradiance=pow(lit,vec3(2.2));
    } else if(displayLighting) irradiance=pow(clamp(irradiance,0.,1.),vec3(2.2));
    vec3 rgb=base*irradiance+texel.rgb*emissive;
    if(power>.1) rgb+=min(specular,vec3(.7))*shine*direct;
    if((layers & 512)!=0) rgb=max(rgb,texel.rgb*.59);
    if((layers & 256)!=0) rgb=texel.rgb*.92;
    if((layers & 1)!=0) rgb+=texture(nightMap,t).rgb;
    if((layers & 4)!=0) {
        vec3 reflected=reflect(-V,n);
        vec2 coord=vec2(atan(reflected.x,reflected.z)/6.283185+.5, .5-asin(clamp(reflected.y,-1.,1.))/3.141593);
        float rim=pow(1.-clamp(dot(V,n),0.,1.),4.);
        // Large authored coefficients on paint carry a gloss mask in the
        // albedo alpha. Keep the direct light and darken reflections at night.
        float mask=(layers & 8)!=0 ? texture(reflectMask,t).r:1.;
        if(reflection>1.) mask*=texel.a;
        float weight=clamp(reflection*mask*.23,0.,.23)*(.60+1.2*rim);
        vec3 environment=texture(reflectMap,coord).rgb*clamp(ambient*1.8,0.,1.);
        rgb=mix(rgb,environment,weight);
    }
    float grazing=pow(1.-clamp(dot(n,V),0.,1.),4.);
    rgb=mix(rgb,horizon,.26*wet*grazing*max(0.,n.y));
    float haze=distanceToEye*fog;
    vec3 fogColor=displayLighting?pow(clamp(ambient+.5*(overhead+sunlight),0.,1.),vec3(2.2)):horizon;
    rgb=mix(fogColor,rgb,exp(-haze*haze));
    color=vec4(pow(max(vec3(0),rgb),vec3(1./2.2)),blending ? alpha:1.);
}
)glsl";

inline constexpr auto depth_v=R"glsl(#version 330 core
layout(location=0) in vec3 position;
layout(location=2) in vec2 texCoord;
uniform mat4 transform;
uniform vec2 slide;
uniform bool reverseU;
out vec2 uv;
void main(){
    gl_Position=transform*vec4(position,1.);
    uv=vec2(reverseU ? 1.-texCoord.x : texCoord.x,texCoord.y)+slide;
}
)glsl";
inline constexpr auto depth_f=R"glsl(#version 330 core
uniform sampler2D albedo, alphaMap, coverage;
uniform bool cutout, useAlphaMap, useCoverage;
uniform float alphaReference, opacity, repeatScale;
in vec2 uv;
void main(){
    if(cutout) {
        vec2 t=uv*repeatScale;
        float alpha=opacity*(useAlphaMap ? texture(alphaMap,t).a : texture(albedo,t).a);
        if(useCoverage) alpha=opacity*texture(coverage,uv).a;
        if(alpha<=alphaReference) discard;
    }
}
)glsl";

inline constexpr auto ui_v=R"glsl(#version 330 core
out vec2 uv;
uniform vec2 origin, u, v, viewport;
void main(){
    uv=vec2(gl_VertexID & 1,gl_VertexID >> 1);
    vec2 p=origin+uv.x*u+uv.y*v;
    gl_Position=vec4(2.*p/viewport*vec2(1.,-1.)+vec2(-1.,1.),0.,1.);
}
)glsl";
inline constexpr auto ui_f=R"glsl(#version 330 core
in vec2 uv;
out vec4 outputColor;
uniform sampler2D image;
uniform int mode;
uniform vec4 tint;
uniform vec2 extent;
uniform float radius;
void main(){
    vec4 color=tint;
    if(mode!=0){
        vec4 c=texture(image,uv);
        if(mode==2) c.rgb=pow(c.rgb,vec3(1./2.2));
        color*=c;
    }
    if(radius>0.0){
        vec2 edge=abs(uv-.5)*extent-.5*extent+radius;
        float d=length(max(edge,0.))+min(max(edge.x,edge.y),0.)-radius;
        color.a*=1.-smoothstep(-.9,.1,d);
    }
    outputColor=color;
}
)glsl";
} // namespace openbus::render::shaders
