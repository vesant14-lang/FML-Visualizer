#pragma once
#include <string>
namespace fml::fx {
inline const char* maskShader() {return R"GLSL(#version 330 core
in vec3 vUV;
out vec4 FragColor;
uniform sampler2D uTexture,uDestination;
uniform vec2 uResolution,uCanvasOrigin,uCanvasSize,uCenter,uSize;
uniform float uFeather,uRotation,uAmount,uInvert;
#ifndef MASK_MODE
uniform int uMode;
#define MASK_MODE uMode
#endif
#ifndef MASK_PASS
uniform int uPass;
#define MASK_PASS uPass
#endif
float matte(vec2 uv) {
    if(any(lessThan(uv,vec2(0))) || any(greaterThan(uv,vec2(1))))return 0.;
    if(MASK_PASS==1)return texture(uTexture,uv).r;
    if(MASK_MODE<3) {
        vec4 c=texture(uTexture,uv);
        // RGB already contains coverage. Do not divide by alpha: transparent
        // white must remain transparent when used as a luminance matte.
        return clamp(MASK_MODE==1 ? c.a : dot(c.rgb,vec3(.2126,.7152,.0722)),0.,1.);
    }
    vec2 canvas=(vec2(uv.x,1.-uv.y)*uResolution-uCanvasOrigin);
    vec2 p=canvas-uCenter*uCanvasSize;
    float a=radians(uRotation),c=cos(a),s=sin(a);
    p=mat2(c,-s,s,c)*p;
    vec2 halfSize=max(vec2(.5),uSize*uCanvasSize*.5);
    float distance;
    if(MASK_MODE==3) distance=(length(p/halfSize)-1.)*min(halfSize.x,halfSize.y);
    else {vec2 d=abs(p)-halfSize;distance=length(max(d,vec2(0)))+min(max(d.x,d.y),0.);}
    return 1.-smoothstep(-.75,.75,distance);
}
void main() {
    if(MASK_PASS==3) {
        // Match the RGBA8 intermediate used by the reference three-pass path.
        // In particular, luma/analytic coverage must not gain extra precision.
        float mask=floor(clamp(matte(vUV.xy),0.,1.)*255.+.5)/255.;
        mask=mix(mask,1.-mask,uInvert);
        FragColor=texture(uDestination,vUV.xy)*mix(1.,mask,uAmount);
        return;
    }
    if(MASK_PASS==2) {
        float mask=texture(uTexture,vUV.xy).r;
        mask=mix(mask,1.-mask,uInvert);
        FragColor=texture(uDestination,vUV.xy)*mix(1.,clamp(mask,0.,1.),uAmount);
        return;
    }
    vec2 axis=MASK_PASS==0 ? vec2(1,0) : vec2(0,1);
    float radius=clamp(uFeather,0.,2048.),sigma=max(radius/3.,.333333),stepSize=max(1.,radius/128.);
    float sum=matte(vUV.xy),weight=1.;
    for(int i=1;i<=128;++i) {
        float distance=float(i)*stepSize;if(distance>radius)break;
        float w=exp(-.5*distance*distance/(sigma*sigma));
        vec2 offset=axis*distance/uResolution;
        sum+=(matte(vUV.xy-offset)+matte(vUV.xy+offset))*w;weight+=2.*w;
    }
    FragColor=vec4(sum/weight);
}
)GLSL";}
// The mode and pass are invariant for a draw. Compile them out instead of
// evaluating dynamic branches for every tap of a feathered mask. Keep the
// generic shader above available as an independent regression reference.
inline std::string specializedMaskShader(int mode,int pass) {
    std::string source=maskShader();
    source.insert(source.find('\n')+1,"#define MASK_MODE "+std::to_string(mode)+"\n#define MASK_PASS "+std::to_string(pass)+"\n");
    return source;
}
}
