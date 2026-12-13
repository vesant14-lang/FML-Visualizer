#pragma once
namespace fml::fx {
inline const char* blackBarsShaderBody() { return R"GLSL(
uniform sampler2D uTexture;
uniform vec2 uResolution;
uniform float uCreativeMix,uCreativeScale;
uniform float uCP0,uCP1,uCP2,uCP3,uCP4,uCP5;
uniform vec3 uCreativeColor;
in vec3 vUV;
in vec4 vColor;
out vec4 fragColor;
void main() {
    vec2 uv=vUV.xy/vUV.z;
    vec4 base=texture(uTexture,uv);
    float amount=clamp(uCreativeMix,0.,1.);
    vec2 thickness=vec2(min(.5,amount*.5*max(.1,uCP5)),amount*.5);
    vec2 offset=clamp(vec2(uCP3,uCP4),vec2(-1),vec2(1))*thickness;
    vec2 p=vec2(uv.x,1.-uv.y);
    vec2 edge=min(p-(thickness+offset),(1.-thickness+offset)-p)*uResolution;
    float distance=uCP0<.5 ? edge.y : uCP0<1.5 ? edge.x : min(edge.x,edge.y);
    float softness=max(0.,uCP2*uCreativeScale);
    // Fade only into the bars: a zero amount never obscures the image.
    float coverage=softness>.001 ? 1.-smoothstep(-softness,0.,distance) : 1.-step(0.,distance);
    if(amount<=0.) coverage=0.;
    if(amount>=1.) coverage=1.;
    float a=coverage*clamp(uCP1,0.,1.);
    // Preserve the owner's coverage, so a group does not paint over siblings.
    fragColor=vec4(mix(base.rgb,uCreativeColor*base.a,a),base.a)*vColor;
}
)GLSL"; }
}
