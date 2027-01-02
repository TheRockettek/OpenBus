#version 450
layout(std140,binding=0) uniform Params {
    vec4 lens;       // horizontal/vertical half-FOV tangents, near/far
    vec4 upWet;      // world up in view coordinates, weather wetness
    vec4 strengths;  // history weight, AO, wet reflections, GI
    vec4 ranges;     // AO, reflection and GI radii; history valid
    vec4 jitter;     // previous minus current jitter in pixels, current jitter
    vec4 grade, tone, focus, zone, iris, shutter, vignette, dye, grain, shift;
};
layout(binding=2) uniform sampler2D worldImage;
layout(binding=3) uniform sampler2D motionImage;
layout(binding=4) uniform sampler2D beforeEffects;
layout(binding=5) uniform sampler2D previousImage;
layout(location=0) out vec4 result;
ivec2 size;
vec4 motionAt(ivec2 p) {
    p=clamp(p,ivec2(0),size-1);
    if(ranges.w<0.) {
        // Direct depth has upward rows matching world colour. No motion or
        // material eligibility is needed for the AO and diffuse bounce path.
        float z=texelFetch(motionImage,ivec2(p.x,size.y-1-p.y),0).r;
        return vec4(0.,0.,z,.125);
    }
    return texelFetch(motionImage,p,0);
}
bool opaque(vec4 m) { return fract(m.a)>=.12 && m.z<.999999; }
float depth(vec4 m) { return lens.z*lens.w/(lens.w-m.z*(lens.w-lens.z)); }
vec3 positionAt(ivec2 p,vec4 m) {
    vec2 uv=(vec2(p)+.5-jitter.zw)/vec2(size);
    vec2 ndc=vec2(uv.x*2.-1.,1.-uv.y*2.);
    float z=depth(m);
    return vec3((ndc-shift.xy)*lens.xy*z,z);
}
vec2 project(vec3 v) {
    vec2 uv=(v.xy/lens.xy/max(v.z,.0001)+shift.xy)*vec2(.5,-.5)+.5;
    return uv*vec2(size)+jitter.zw;
}
bool inside(vec2 p) { return all(greaterThanEqual(p,vec2(1.))) && all(lessThan(p,vec2(size)-1.)); }
vec3 source(ivec2 p) {
    p=clamp(p,ivec2(0),size-1);
    return texelFetch(worldImage,ivec2(p.x,size.y-1-p.y),0).rgb;
}
vec3 linearColor(vec3 color) { return pow(max(color,vec3(0.)),vec3(2.2)); }
vec3 normalAt(ivec2 p,vec3 center) {
    vec3 left=positionAt(p-ivec2(1,0),motionAt(p-ivec2(1,0)));
    vec3 right=positionAt(p+ivec2(1,0),motionAt(p+ivec2(1,0)));
    vec3 top=positionAt(p-ivec2(0,1),motionAt(p-ivec2(0,1)));
    vec3 bottom=positionAt(p+ivec2(0,1),motionAt(p+ivec2(0,1)));
    vec3 dx=abs(left.z-center.z)<abs(right.z-center.z)?center-left:right-center;
    vec3 dy=abs(top.z-center.z)<abs(bottom.z-center.z)?center-top:bottom-center;
    vec3 n=cross(dx,dy);
    if(dot(n,n)<1e-12) return -normalize(center);
    n=normalize(n);
    return dot(n,center)>0.?-n:n;
}
// Depth and normal weighted nearby geometry. The small fixed disk bounds
// sampling cost and the metre radius remains stable with render scale.
vec4 gather(ivec2 p,vec3 center,vec3 n,float radius,bool bounce) {
    float projected=min(96.,radius*float(size.y)/(2.*lens.y*center.z));
    vec3 sum=vec3(0.);
    float weight=0.;
    for(int i=0;i<12;++i) {
        float angle=float(i)*2.39996323;
        vec2 offset=vec2(cos(angle),sin(angle))*projected*sqrt((float(i)+.5)/12.);
        vec2 q=vec2(p)+offset;
        if(!inside(q)) continue;
        ivec2 pixel=ivec2(q);
        vec4 m=motionAt(pixel);
        if(!opaque(m)) continue;
        vec3 delta=positionAt(pixel,m)-center;
        float d=length(delta);
        float w=max(dot(n,delta/max(d,.0001))-.05,0.)*(1.-smoothstep(.2*radius,radius,d));
        if(bounce) sum+=linearColor(source(pixel))*w;
        weight+=w;
    }
    return vec4(sum/12.,weight/12.);
}
vec3 wetReflection(ivec2 p,vec3 center,vec3 n,vec3 original) {
    vec3 direction=reflect(normalize(center),n);
    float previousDistance=0.;
    for(int i=1;i<=24;++i) {
        float distance=ranges.y*pow(float(i)/24.,1.5);
        vec3 ray=center+n*.06+direction*distance;
        if(ray.z<lens.z) break;
        vec2 q=project(ray);
        if(!inside(q)) break;
        ivec2 samplePixel=ivec2(q);
        vec4 m=motionAt(samplePixel);
        if(!opaque(m)) { previousDistance=distance; continue; }
        float z=depth(m);
        float difference=ray.z-z;
        float tolerance=max(.12,.015*z)+abs(direction.z)*(distance-previousDistance);
        if(difference>=0. && difference<tolerance && length(q-vec2(p))>3.) {
            vec2 uv=q/vec2(size);
            float fade=smoothstep(0.,.06,min(min(uv.x,uv.y),min(1.-uv.x,1.-uv.y)));
            float fresnel=.02+.98*pow(1.-clamp(dot(-normalize(center),n),0.,1.),5.);
            return mix(original,linearColor(source(samplePixel)),strengths.z*upWet.w*fresnel*fade*(1.-distance/ranges.y));
        }
        previousDistance=distance;
    }
    return original;
}
// Blur radii are in render pixels. Reject foreground taps on distant
// subjects and depth discontinuities along the shutter trail.
vec3 photograph(ivec2 p, vec4 m, float z, vec3 current) {
    vec2 uv=(vec2(p)+.5)/vec2(size);
    vec2 edge=uv*2.-1.;
    float radius=0.;
    if(focus.x==1.) {
        float coc=focus.z*abs(z-focus.y)/max(z,.001);
        radius=min(coc,z<focus.y?iris.x:iris.y);
    } else if(focus.x==2.) {
        radius=iris.x*(1.-smoothstep(zone.x,zone.y,z))+iris.y*smoothstep(zone.z,zone.w,z);
    }
    float speed=length(m.xy);
    vec2 trail=vec2(0.);
    if(shutter.x>0. && m.a>.5 && speed>shutter.y && ranges.w>0.)
        trail=m.xy*min(1.,shutter.z/speed)*shutter.x;

    vec3 light=linearColor(current);
    if(radius>.5 || length(trail)>.5) {
        float weight=1.;
        float sector=6.2831853/focus.w;
        vec2 squeeze=exp2(vec2(-vignette.w,vignette.w));
        for(int i=0;i<32;++i) {
            float t=(float(i)+.5)/32.;
            float a=float(i)*2.3999632;
            float polygon=cos(.5*sector)/cos(mod(a,sector)-.5*sector);
            vec2 disk=vec2(cos(a),sin(a))*sqrt(t)*mix(polygon,1.,iris.z);
            if(length(disk+edge*iris.w) > 1.) continue;
            vec2 offset=disk*radius*squeeze+trail*(fract(t*13.)-.5);
            ivec2 q=p+ivec2(round(offset));
            float d=depth(motionAt(q));
            if(length(trail)>.5 && abs(d-z)>max(.01,z*shutter.w)) continue;
            if(d<z*.97 && d<focus.y) continue;
            light+=linearColor(source(q));
            weight++;
        }
        light/=weight;
    }
    light*=grade.x*exp2(vec3(tone.x,-tone.y,-tone.x));
    vec3 c=pow(max(light,vec3(0.)),vec3(1./2.2));
    float luma=dot(c,vec3(.2126,.7152,.0722));
    c=mix(vec3(luma),c,grade.z);
    c=(c-.5)*grade.y+.5+grade.w+mix(tone.z,tone.w,smoothstep(.1,.9,luma));
    vec2 q=abs(uv-grain.xy)*2.;
    float r=mix(max(q.x,q.y),length(q),vignette.z);
    c=mix(c,dye.rgb,vignette.x*smoothstep(1.-vignette.y,1.4142,r));
    if(dye.w>0.) {
        vec2 cell=floor(vec2(p)/(grain.w==1.?2.:1.));
        vec3 noise=fract(sin(dot(cell,vec2(12.9898,78.233))+vec3(0.,13.,41.))*43758.5453)-.5;
        c+=(grain.w==2.?noise:noise.xxx)*dye.w*.25*(1.-grain.z*clamp(luma,0.,1.));
    }
    return clamp(c,0.,64.);
}

void main() {
    size=textureSize(motionImage,0);
    ivec2 p=ivec2(gl_FragCoord.xy);
    vec4 m=motionAt(p);
    vec3 current=source(p);
    float z=depth(m);
    if(opaque(m) && (strengths.y>0. || strengths.z>0. || strengths.w>0.)) {
        vec3 center=positionAt(p,m);
        vec3 n=normalAt(p,center);
        vec3 light=linearColor(current);
        if(strengths.y>0.) light*=1.-clamp(gather(p,center,n,ranges.x,false).a*2.5,0.,.8)*strengths.y;
        if(strengths.w>0.) light+=gather(p,center,n,ranges.z,true).rgb*strengths.w*.8;
        if(strengths.z>0. && upWet.w>0. && fract(m.a)>.3 && dot(n,upWet.xyz)>.6)
            light=wetReflection(p,center,n,light);
        current=pow(max(light,vec3(0.)),vec3(1./2.2));
    }
    // Reproject the previous rendered sample. Clamp colour to the current
    // neighbourhood and reject disocclusions, new geometry and particles.
    if(strengths.x>0. && ranges.w>0. && m.a>.5 && opaque(m)) {
        vec2 prior=vec2(p)+.5+m.xy+jitter.xy;
        vec3 pre=texelFetch(beforeEffects,ivec2(p.x,size.y-1-p.y),0).rgb;
        if(inside(prior) && length(pre-source(p))<.025) {
            vec4 old=texture(previousImage,prior/vec2(size));
            if(abs(old.a-z)<max(.05,z*.025)) {
                vec3 low=current,high=current;
                for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
                    vec3 c=source(p+ivec2(x,y));
                    low=min(low,c); high=max(high,c);
                }
                current=mix(current,clamp(old.rgb,low,high),strengths.x);
            }
        }
    }
    if(grade.x>=0.) current=photograph(p,m,z,current);
    result=vec4(current,z);
}
