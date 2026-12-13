#pragma once
namespace fml::fx {
inline const char* blurPassShaderBody() { return R"GLSL(
in vec3 vUV;
out vec4 FragColor;
uniform sampler2D uTexture,uOriginal;
uniform vec2 uResolution;
uniform float uRadiusX,uRadiusY,uAngle,uBias,uMix;
vec4 source(vec2 uv) {
    return any(lessThan(uv,vec2(0))) || any(greaterThan(uv,vec2(1))) ? vec4(0) : texture(uTexture,uv);
}
void main() {
    vec2 uv=vUV.xy;
#if PASS == 7
    FragColor=mix(texture(uOriginal,uv),source(uv),clamp(uMix,0.,1.));
#else
    float radius=clamp(PASS==5 ? uRadiusX : uRadiusY,0.,512.);
    float angle=radians(uAngle+(PASS==5 ? 0. : 90.));
    vec2 axis=vec2(cos(angle),-sin(angle))/uResolution;
    vec2 centre=uv+axis*radius*uBias;
    vec4 total=source(centre);float weight=1.,sigma=max(radius/3.,.333333);
    // Contiguous pairs instead of 25 taps spread apart at large radii.
    for(int i=1;i<=512;i+=2) {
        float a=float(i);if(a>radius) break;
        float b=a+1.,wa=exp(-.5*a*a/(sigma*sigma));
        float wb=b<=radius ? exp(-.5*b*b/(sigma*sigma)) : 0.;
        float w=wa+wb,offset=(a*wa+b*wb)/max(w,1e-12);
        total+=(source(centre-axis*offset)+source(centre+axis*offset))*w;weight+=2.*w;
    }
    FragColor=total/weight;
#endif
}
)GLSL"; }
}
