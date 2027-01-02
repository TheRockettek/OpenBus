#version 450
layout(std140, binding=0) uniform Params {
    mat4 moonToWorld;
    vec3 forward; float overcast;
    vec3 rightAxis; float seconds;
    vec3 upAxis; float skyBlend;
    vec3 zenith; float skyExposure;
    vec3 horizon; float moonlight;
    vec3 sunlight; float starlight;
    vec3 sun; bool hasSky;
    vec3 moon; bool hasSun;
    vec3 cloudOrigin; bool hasClouds;
    bool solidCloud;
    float scattering, cloudOpacity, cloudScale;
};
layout(binding=2) uniform sampler2D skyBase;
layout(binding=3) uniform sampler2D skyOverlay;
layout(binding=4) uniform sampler2D sunMap;
layout(binding=5) uniform sampler2D moonMap;
layout(binding=6) uniform sampler2D cloudMap;
layout(location=0) in vec2 position;
layout(location=0) out vec4 color;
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
#ifdef OPENBUS_ENHANCED
    if(scattering>0.) {
        float mu=dot(v,sun);
        float airMass=1./max(.08,h+.12);
        vec3 trans=exp(-vec3(.12,.24,.50)*airMass);
        const float g=.76;
        float rayleigh=.75*(1.+mu*mu);
        float mie=(1.-g*g)/pow(max(.05,1.+g*g-2.*g*mu),1.5);
        vec3 scattered=vec3(.24,.48,1.)*(1.-trans)*rayleigh+
                       sunlight*.04*mie*(1.-exp(-.25*airMass));
        sky=mix(sky,scattered*sunlight*smoothstep(-.12,.12,sun.y),scattering*(1.-overcast*.65));
    }
#endif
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
            vec2 p=v.xz/(.06+h)*2.2/cloudScale;
            p+=vec2(seconds*.0037,seconds*.001);
            c=clouds(p);
            opacity=smoothstep(.77-overcast*.57,.97-overcast*.6,c);
        }
        opacity*=smoothstep(.018,.16,h)*cloudOpacity;
        vec3 vapor=(horizon*(.8+c*.18)+sunlight*(.21+.45*pow(d,8.)))*tint;
        sky=mix(sky,vapor,opacity);
        transmission*=1.-opacity;
    }
    vec3 value=max(vec3(0),sky);
    vec3 srgb=mix(1.055*pow(value,vec3(1./2.4))-.055,12.92*value,lessThanEqual(value,vec3(.0031308)));
    color=vec4(srgb,1.-transmission);
}
