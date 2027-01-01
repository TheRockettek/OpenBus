#version 450
#extension GL_GOOGLE_include_directive : require
#include "surface.glsl"
#include "addressing.glsl"
#include "size_fade.glsl"
#ifdef OPENBUS_TEXTURE_SLOTS
#define albedo images[nonuniformEXT(packetIndex >> OPENBUS_PACKET_BITS)]
layout(binding=3) uniform sampler2DShadow shadowMap;
#define nightMap packetImage(2)
#define lightMap packetImage(3)
#define reflectMap packetImage(4)
#define reflectMask packetImage(5)
#define alphaMap packetImage(6)
#define bumpMap packetImage(7)
#define coverage packetImage(8)
#define detailMap packetImage(9)
#define groundMap packetImage(10)
#define lightMap1 packetImage(11)
#define lightMap2 packetImage(12)
#define lightMap3 packetImage(13)
#else
layout(binding=2) uniform sampler2D albedo;
layout(binding=3) uniform sampler2DShadow shadowMap;
layout(binding=4) uniform sampler2D nightMap;
layout(binding=5) uniform sampler2D lightMap;
layout(binding=6) uniform sampler2D reflectMap;
layout(binding=7) uniform sampler2D reflectMask;
layout(binding=8) uniform sampler2D alphaMap;
layout(binding=9) uniform sampler2D bumpMap;
layout(binding=10) uniform sampler2D coverage;
layout(binding=11) uniform sampler2D detailMap;
layout(binding=12) uniform sampler2D groundMap;
layout(binding=13) uniform sampler2D lightMap1;
layout(binding=14) uniform sampler2D lightMap2;
layout(binding=15) uniform sampler2D lightMap3;
#endif
layout(location=0) in vec3 P;
layout(location=1) in vec3 N;
layout(location=2) in vec3 lightSpace;
layout(location=3) in vec2 uv;
layout(location=0) out vec4 color;
float contactTransmission(vec3 n) {
    if(!params.ground || n.y<=.2) return 1.;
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
#ifdef OPENBUS_ENHANCED
float cascadeFilter(vec3 l,float tile,float cosine) {
    l.z-=max(.000065,.00045*(1.-cosine));
    vec2 stepSize=1./vec2(textureSize(shadowMap,0));
    l.x=(l.x+tile)*.5;
    float result=0.;
    for(int i=-1;i<=1;i++) for(int j=-1;j<=1;j++)
        result+=texture(shadowMap,l+vec3(vec2(i,j)*stepSize,0.));
    return result/9.;
}
#endif
float occlusion(float cosine){
    vec3 l=lightSpace;
    float fade=smoothstep(.40,.49,max(abs(l.x-.5),abs(l.y-.5)));
    if(!shadows || fade>=1. || l.z<=0. || l.z>=1.) return 1.;
#ifdef OPENBUS_ENHANCED
    if(cascadeScale>0.) {
        vec3 nearL=vec3((l.xy-.5)*cascadeScale+.5,l.z);
        float edge=max(abs(nearL.x-.5),abs(nearL.y-.5));
        float nearWeight=1.-smoothstep(.36,.48,edge);
        float farShadow=nearWeight<1. ? cascadeFilter(l,0.,cosine):1.;
        float nearShadow=nearWeight>0. ? cascadeFilter(nearL,1.,cosine):1.;
        return mix(mix(farShadow,nearShadow,nearWeight),1.,fade);
    }
#endif
    l.z-=max(.000065,.00045*(1.-cosine));
    vec2 stepSize=1./vec2(textureSize(shadowMap,0));
    float value=0.;
    for(int i=-1;i<=1;i++) for(int j=-1;j<=1;j++)
        value+=texture(shadowMap, l+vec3(vec2(i,j)*stepSize,0.));
    return mix(value/9.,1.,fade);
}
void main() {
    if(!sizeFadeVisible(params.sizeFade, gl_FragCoord.xy)) discard;
    vec2 t=uv*params.repeats.x;
    vec4 texel=materialSample(albedo,t);
    float alpha=params.diffuse.a*texel.a;
    // The explicit transparency map replaces albedo alpha. Several car
    // paints use the albedo channel solely for reflection strength.
    if((params.layers & 16)!=0) alpha=params.diffuse.a*materialSample(alphaMap,t).a;
    // Tile stage 3 selects the paint mask's alpha independently of both
    // RGB textures, including their unused or transparent alpha channels.
    if((params.layers & 64)!=0) alpha=params.diffuse.a*texture(coverage,uv).a;
    if(params.cutout ? alpha<=params.alphaReference : (params.blending && alpha<.003)) discard;
    vec3 n=dot(N,N)>.00001 ? normalize(N):vec3(0,1,0);
    vec3 V=-P;
    float distanceToEye=length(V);
    V/=max(distanceToEye,.0001);
    if(params.twoSided && dot(n,V)<0.) n=-n;
    if((params.layers & 32)!=0) {
        // Reconstruct the tangent frame in upward screen Y.
        vec3 e1=dFdx(P),e2=dFdy(P);
        vec2 t1=dFdx(t),t2=dFdy(t);
        vec3 s=cross(e2,n)*t1.x+cross(n,e1)*t2.x;
        vec3 b=cross(e2,n)*t1.y+cross(n,e1)*t2.y;
        float m=inversesqrt(max(1.e-8,max(dot(s,s),dot(b,b))));
        vec3 perturb=materialSample(bumpMap,t).rgb*2.-1.;
        n=normalize(n+(perturb.x*s+perturb.y*b)*m*params.bump);
    }
    vec3 base=texel.rgb*params.diffuse.rgb;
    if((params.layers & 128)!=0) {
        // Recovered terrain stages 1 and 2 both use D3DTOP_MODULATE.
        base*=texture(detailMap,uv*params.repeats.y).rgb;
    }
    float incidence=max(dot(n,sun),0.);
    float shade=incidence>0. ? occlusion(incidence):1.;
    float transmission=contactTransmission(n);
    vec3 fill=(ambient*(displayLighting?1.:.76+.24*n.y)+overhead*max(n.y,0.))*transmission;
    vec3 direct=sunlight*(shade*incidence)*mix(.34,1.,transmission);
    vec3 lightDir=P-lampPosition;
    float r=length(lightDir);
    if(params.receiveLamp && headlights>0. && r<lampRange) {
        lightDir/=max(.03,r);
        float cone=smoothstep(lampOuter,lampInner,dot(lightDir,lampDirection))*
                   (1.-smoothstep(.04,.19,lightDir.y));
        float attenuation=(1.-smoothstep(.34,1.,r/lampRange))/(1.+.004*r*r);
        direct+=lampColor*headlights*cone*attenuation*(1.22+1.50*max(0.,-dot(n,lightDir)));
    }
    // Legacy terrain irradiance spans a three-tile square. The centre
    // third covers the owner. Junctions and splines can cross its seams.
    bool useGround=(params.layers & 1024)!=0;
    if(useGround) {
        vec2 tile=(P.xz-params.groundRegion.xy)*params.groundRegion.z;
        vec2 coord=vec2(tile.x+1.,2.-tile.y)/3.;
        useGround=all(greaterThanEqual(coord,vec2(0))) && all(lessThanEqual(coord,vec2(1)));
        coord+=.5/vec2(textureSize(groundMap,0));
        vec3 irradiance=texture(groundMap,coord).rgb;
        if(useGround) fill+=irradiance*params.groundRegion.w*(.35+.65*max(0.,n.y))*transmission;
    }
    for(int k=0;k<lightCount;++k) {
        if((!params.receiveMap || useGround) && lightColor[k].w>.5) continue;
        vec3 toward=lightPosition[k].xyz-P;
        float d2=dot(toward,toward);
        float reach=lightPosition[k].w;
        if(d2>=reach*reach) continue;
        float falloff=1.-sqrt(d2)/reach;
        float cosine=max(dot(n,toward*inversesqrt(max(d2,.0001))),0.);
        direct+=lightColor[k].rgb*(.35+.65*cosine)*falloff*falloff;
    }
    float shine=pow(max(0.,dot(n,normalize(V+sun))),clamp(params.power,2.,160.));
    // Fixed-function lights and the baked lamp map were multiplied into
    // display RGB. Convert the sum once before applying it to linear albedo.
    vec3 irradiance=fill+direct;
    // TMaterialMan 007fe81d. ADDSMOOTH combines each enabled map
    // with diffuse light in display space before albedo modulation.
    if((params.layers & (2|4096|8192|16384))!=0) {
        vec3 lit=clamp(irradiance,0.,1.);
        if(!displayLighting) lit=pow(lit,vec3(1./2.2));
        if((params.layers & 2)!=0) lit+=materialSample(lightMap,t).rgb*(1.-lit);
        if((params.layers & 4096)!=0) lit+=materialSample(lightMap1,t).rgb*(1.-lit);
        if((params.layers & 8192)!=0) lit+=materialSample(lightMap2,t).rgb*(1.-lit);
        if((params.layers & 16384)!=0) lit+=materialSample(lightMap3,t).rgb*(1.-lit);
        irradiance=pow(lit,vec3(2.2));
    } else if(displayLighting) irradiance=pow(clamp(irradiance,0.,1.),vec3(2.2));
    // Overlapping lamps must not amplify filtered display ink beyond its
    // source colour. Preserve separately authored emission and night maps.
    if((params.layers & 512)!=0) irradiance=min(irradiance,vec3(1.));
    vec3 rgb=base*irradiance+texel.rgb*params.emissive;
    if(params.power>.1) rgb+=min(params.specular,vec3(.7))*shine*direct;
    if((params.layers & 512)!=0) rgb=max(rgb,texel.rgb*.59);
    if((params.layers & 256)!=0) rgb=texel.rgb*.92;
    if((params.layers & 1)!=0) rgb+=materialSample(nightMap,t).rgb;
    if((params.layers & 4)!=0) {
        vec3 reflected=reflect(-V,n);
        vec2 coord=vec2(atan(reflected.x,reflected.z)/6.283185+.5, .5-asin(clamp(reflected.y,-1.,1.))/3.141593);
        float rim=pow(1.-clamp(dot(V,n),0.,1.),4.);
        // Large authored coefficients on paint carry a gloss mask in the
        // albedo alpha. Keep the direct light and darken reflections at night.
        float mask=(params.layers & 8)!=0 ? materialSample(reflectMask,t).r:1.;
        if(params.reflection>1.) mask*=texel.a;
        bool vehiclePaint=(params.layers & 32768)!=0;
        float strength=vehiclePaint?.085:.23;
        float weight=clamp(params.reflection*mask*strength,0.,strength)*(.60+(vehiclePaint?.8:1.2)*rim);
        vec3 environment=materialSample(reflectMap,coord).rgb*clamp(ambient*1.8,0.,1.);
        rgb=mix(rgb,environment,weight);
    }
    float grazing=pow(1.-clamp(dot(n,V),0.,1.),4.);
    rgb=mix(rgb,horizon,.26*wet*grazing*max(0.,n.y));
#ifdef OPENBUS_ENHANCED
    if(enhancement.x>0. && params.ground) {
        // Water darkens diffuse road colour and adds a rough dielectric
        // Fresnel reflection. It follows authored precipitation and wetness.
        float water=clamp(wet*enhancement.x*max(n.y,0.),0.,1.);
        float fresnel=.02+.98*pow(1.-clamp(dot(n,V),0.,1.),5.);
        float glint=pow(max(0.,dot(n,normalize(V+sun))),96.)*shade;
        rgb=mix(rgb*(1.-.36*water),horizon,water*fresnel*.65);
        rgb+=sunlight*water*glint*.35;
    }
#endif
    float haze=distanceToEye*fog;
    vec3 fogColor=displayLighting?pow(clamp(ambient+.5*(overhead+sunlight),0.,1.),vec3(2.2)):horizon;
    rgb=mix(fogColor,rgb,exp(-haze*haze));
#ifdef OPENBUS_ENHANCED
    if(enhancement.y>0.) {
        // Single scattering along the view ray, with separate molecular
        // Rayleigh and forward aerosol phase terms.
        float mu=dot(-V,sun);
        float rayleigh=.75*(1.+mu*mu);
        const float g=.76;
        float mie=(1.-g*g)/pow(max(.05,1.+g*g-2.*g*mu),1.5);
        vec3 extinction=vec3(.32,.56,1.)*distanceToEye*.00035*enhancement.y;
        vec3 transmission=exp(-extinction);
        vec3 air=horizon*rayleigh*.55+sunlight*mie*.07;
        rgb=rgb*transmission+air*(1.-transmission);
    }
    if(enhancement.z>0.) {
        // Integrate exponential height density analytically along the
        // segment. The ground reference follows the local road elevation.
        float scale=enhancement.w;
        float y0=max(-fogGround,0.);
        float y1=max(P.y-fogGround,0.);
        float delta=(y1-y0)/scale;
        float density=abs(delta)<.001 ? exp(-y0/scale) :
            (exp(-y0/scale)-exp(-y1/scale))/delta;
        float depth=distanceToEye*max(density,0.)*enhancement.z*.012;
        rgb=mix(fogColor,rgb,exp(-depth));
    }
#endif
    color=vec4(pow(max(vec3(0),rgb),vec3(1./2.2)),params.blending ? alpha:1.);
}
