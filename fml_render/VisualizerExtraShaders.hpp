#pragma once
namespace fml::fx {
inline const char* visualizerExtraShaderBody() { return R"(
uniform sampler2D uTexture;
uniform vec2 uResolution;
uniform float uCreativeMix;
uniform vec3 uCreativeColor;
uniform float uCP0,uCP1,uCP2,uCP3,uCP4;
uniform float uCreativeScale;
in vec3 vUV;
in vec4 vColor;
out vec4 fragColor;
vec4 sampleAt(vec2 uv) {
    return any(lessThan(uv,vec2(0))) || any(greaterThan(uv,vec2(1))) ? vec4(0) : texture(uTexture,uv);
}
float luminanceAt(vec2 uv) {
    vec4 c=sampleAt(uv);
    return dot(c.a>.00001 ? c.rgb/c.a : vec3(0),vec3(.2126,.7152,.0722));
}
void main() {
    vec2 uv=vUV.xy/vUV.z;
    vec4 base=texture(uTexture,uv), result=base;
    vec3 rgb=base.a>0.00001 ? base.rgb/base.a : vec3(0);
#if FX_TYPE == 17
    float grey=dot(rgb,vec3(.2126,.7152,.0722));
    float saturation=max(rgb.r,max(rgb.g,rgb.b))-min(rgb.r,min(rgb.g,rgb.b));
    float amount=uCP0>=0. ? uCP0*(1.-saturation) : uCP0;
    result.rgb=clamp(mix(vec3(grey),rgb,max(0.,(1.+amount)*uCP1)),0.,1.)*base.a;
#elif FX_TYPE == 18
    // Compare chrominance, not brightness, so lit and shadowed screens key together.
    vec3 key=uCreativeColor;
    vec2 chroma=vec2(dot(rgb,vec3(-.169,-.331,.5)),dot(rgb,vec3(.5,-.419,-.081)));
    vec2 keyChroma=vec2(dot(key,vec3(-.169,-.331,.5)),dot(key,vec3(.5,-.419,-.081)));
    float distanceToKey=length(chroma-keyChroma)*1.41421356;
    float matte=smoothstep(uCP0,uCP0+max(.001,uCP1),distanceToKey);
    vec3 axis=key-vec3(min(key.r,min(key.g,key.b)));
    axis/=max(.001,length(axis));
    float spill=max(0.,dot(rgb,axis)-dot(rgb,vec3(1)-axis)*.5);
    rgb=clamp(rgb-axis*spill*uCP2*(1.-smoothstep(uCP0,uCP0+uCP1*3.,distanceToKey)),0.,1.);
    result=vec4(rgb*base.a*matte,base.a*matte);
#elif FX_TYPE == 19
    vec2 centre=vec2(uCP2,1.-uCP3);
    float aspect=uResolution.x/max(1.,uResolution.y);
    vec2 p=(uv-centre)*vec2(aspect,1.)*2./max(.01,uCP1);
    vec2 q=p*(1.+uCP0*dot(p,p))/(2.*vec2(aspect,1.))+centre;
    result=any(lessThan(q,vec2(0))) || any(greaterThan(q,vec2(1))) ? vec4(0) : texture(uTexture,q);
#elif FX_TYPE == 20
    result.rgb=clamp(rgb*exp2(vec3(uCP0,uCP1,uCP2)),0.,1.)*base.a;
#elif FX_TYPE == 21
    result.rgb=mix(rgb,vec3(1)-rgb,clamp(uCP0,0.,1.))*base.a;
#elif FX_TYPE == 22
    vec3 mask=smoothstep(vec3(uCP0),vec3(uCP0+max(.001,uCP1)),rgb);
    result.rgb=mix(rgb,vec3(1)-rgb,mask)*base.a;
#elif FX_TYPE == 23
    vec2 d=vec2(max(.5,uCP1*uCreativeScale))/uResolution;
    float a=luminanceAt(uv+vec2(-d.x,-d.y)),b=luminanceAt(uv+vec2(0,-d.y)),c=luminanceAt(uv+vec2(d.x,-d.y));
    float l=luminanceAt(uv+vec2(-d.x,0)),r=luminanceAt(uv+vec2(d.x,0));
    float e=luminanceAt(uv+vec2(-d.x,d.y)),f=luminanceAt(uv+vec2(0,d.y)),g=luminanceAt(uv+d);
    float edge=clamp(length(vec2(-a+c-2.*l+2.*r-e+g,-a-2.*b-c+e+2.*f+g))*uCP0,0.,1.);
    result.rgb=clamp(rgb*uCP2+edge*uCreativeColor,0.,1.)*base.a;
#elif FX_TYPE == 24
    vec2 p=uv*uResolution/max(.01,uCreativeScale);
    float shade=dot(rgb,vec3(.2126,.7152,.0722));
    float spacing=max(3.,uCP0),width=min(spacing*.45,uCP1);
    float line1=1.-smoothstep(width,width+1.,abs(mod(p.x+p.y+spacing*.5,spacing)-spacing*.5));
    float line2=1.-smoothstep(width,width+1.,abs(mod(p.x-p.y+spacing*.5,spacing)-spacing*.5));
    float ink=max(line1*(1.-smoothstep(.35,.75,shade)),line2*(1.-smoothstep(.1,.4,shade)));
    result.rgb=mix(vec3(1.-ink),rgb*(1.-ink),uCP2)*base.a;
#elif FX_TYPE == 25
    float angle=radians(uCP4); vec2 axis=vec2(sin(angle),cos(angle));
    float distanceToFocus=abs(dot(vec2(uv.x,1.-uv.y)-vec2(.5,uCP1),axis));
    float radius=uCP0*uCreativeScale*smoothstep(uCP2*.5,uCP2*.5+max(.001,uCP3),distanceToFocus);
    vec4 total=vec4(0);float weight=0.;
    for(int j=-3;j<=3;++j) for(int i=-3;i<=3;++i) {
        vec2 offset=vec2(i,j)/3.; float w=exp(-dot(offset,offset)*2.);
        total+=sampleAt(uv+offset*radius/uResolution)*w;weight+=w;
    }
    result=total/weight;
#elif FX_TYPE == 26
    float radius=max(2.,uCP0*uCreativeScale);
    vec2 p=uv*uResolution/radius;
    float q=2./3.*p.x,r=-p.x/3.+.577350269*p.y;
    vec3 cube=vec3(q,-q-r,r), rounded=floor(cube+.5),diff=abs(rounded-cube);
    if(diff.x>diff.y && diff.x>diff.z) rounded.x=-rounded.y-rounded.z;
    else if(diff.y>diff.z) rounded.y=-rounded.x-rounded.z; else rounded.z=-rounded.x-rounded.y;
    vec2 centre=vec2(1.5*rounded.x,1.732050808*(rounded.z+rounded.x*.5))*radius/uResolution;
    result=sampleAt(centre);
#elif FX_TYPE == 27
    float light=pow(clamp(dot(rgb,vec3(.2126,.7152,.0722))+uCP2,0.,1.),max(.1,uCP1));
    result.rgb=mix(rgb,uCreativeColor*light,clamp(uCP0,0.,1.))*base.a;
#endif
    fragColor=mix(base,result,clamp(uCreativeMix,0.,1.))*vColor;
}
)"; }
}
