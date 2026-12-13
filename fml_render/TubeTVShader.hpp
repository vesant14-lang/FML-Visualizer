#pragma once
// Horizontal sync wave and radial CRT curvature adapted from Apocalypse CRT:
// Copyright (c) 2025 Maddest Labs, MIT. See THIRD-PARTY-NOTICES.md.
// No accumulated clock, external reflections or borrowed bloom pass.
namespace fml::fx {
inline const char* tubeTVShaderBody() { return R"GLSL(
uniform sampler2D uTexture;
uniform vec2 uResolution;
uniform float uCreativeMix,uCreativeScale,uCreativeTime;
uniform float uCP0,uCP1,uCP2,uCP3,uCP4,uCP5;
uniform float uCD0,uCD1,uCD2,uCD3,uCD4,uCD5;
in vec3 vUV;
in vec4 vColor;
out vec4 fragColor;
const float PI=3.14159265359;
vec4 source(vec2 uv) {
    return any(lessThan(uv,vec2(0))) || any(greaterThan(uv,vec2(1))) ? vec4(0) : texture(uTexture,uv);
}
float noiseAt(vec2 p) {p=fract(p*vec2(123.34,456.21));p+=dot(p,p+45.32);return fract(p.x*p.y);}
void main() {
    vec2 uv=vUV.xy/vUV.z,doc=vec2(uv.x,1.-uv.y);
    vec2 px=max(.001,uCreativeScale)/uResolution;
    float time=uCreativeTime,phase=fract(time/max(.1,uCD0)),duty=clamp(uCP2,.05,1.);
    // The reference's short sync bursts become an editable stable duty cycle.
    float waveStrength=duty>=.999 ? 1. : phase<duty ? sin(phase/duty*PI) : 0.;
    vec2 centred=doc-.5;
    vec2 q=doc+centred*dot(centred,centred)*max(0.,uCP3);
    q.x+=sin(doc.y*max(.1,uCP1)*2.*PI+time*5.)*uCP0*px.x*waveStrength;
    q.x+=(noiseAt(vec2(floor(doc.y/px.y),floor(time*24.)))-.5)*uCD5*px.x;
    if(abs(uCD4)>.00001) q.y=fract(q.y+time*uCD4);
    q.y=1.-q.y;
    vec2 shift=vec2(max(0.,uCP4)*px.x,0);
    vec4 r=source(q+shift),g=source(q),b=source(q-shift);
    float a=max(r.a,max(g.a,b.a));
    vec3 rgb=vec3(r.r,g.g,b.b);
    vec2 pixel=doc/px;
    float scan=.5+.5*cos(pixel.y/max(1.,uCD1)*2.*PI);
    float scanVisible=1.-smoothstep(.5,1.,fwidth(pixel.y/max(1.,uCD1)));
    rgb*=1.-clamp(uCP5,0.,1.)*scan*scanVisible;
    float grille=.5+.5*cos(pixel.x*2.*PI/3.);
    rgb*=1.-clamp(uCD3,0.,1.)*grille*(1.-smoothstep(.5,1.,fwidth(pixel.x/3.)));
    rgb+=(noiseAt(floor(pixel)+floor(time*24.))-.5)*max(0.,uCD2)*a;
    vec4 result=vec4(clamp(rgb,vec3(0),vec3(a)),a);
    fragColor=mix(texture(uTexture,uv),result,clamp(uCreativeMix,0.,1.))*vColor;
}
)GLSL"; }
}
