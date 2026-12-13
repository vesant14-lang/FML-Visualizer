#pragma once
namespace fml::fx {
inline const char* passVertexShader() { return R"GLSL(#version 330 core
out vec3 vUV;
out vec4 vColor;
void main() {
    vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);
    vUV=vec3(p,1); vColor=vec4(1);
    gl_Position=vec4(p*2.-1.,0,1);
}
)GLSL"; }
inline const char* lightShaderBody() { return R"GLSL(
in vec3 vUV;
out vec4 FragColor;
uniform sampler2D uTexture,uOriginal;
uniform vec2 uResolution;
uniform float uRadius,uStrength,uThreshold,uKnee,uMix,uColourRetention,uGlowOnly;
uniform vec3 uTint;
vec4 sampleAt(vec2 uv) {
    // Transparent beyond the canvas: no stretched borders around a halo.
    if(any(lessThan(uv,vec2(0))) || any(greaterThan(uv,vec2(1)))) return vec4(0);
    return texture(uTexture,uv);
}
void main() {
    vec2 uv=vUV.xy;
#if PASS == 1
    vec4 c=sampleAt(uv);
    vec3 straight=c.a>1e-5 ? c.rgb/c.a : vec3(0);
    float b=max(straight.r,max(straight.g,straight.b));
    float knee=max(.001,uKnee);
    float soft=clamp(b-uThreshold+knee,0.,2.*knee);
    soft=soft*soft/(4.*knee);
    float contribution=max(b-uThreshold,soft)/max(1e-5,b);
    FragColor=vec4(c.rgb*contribution,c.a*contribution);
#elif PASS == 2 || PASS == 3
    vec2 axis=PASS==2 ? vec2(1,0) : vec2(0,1);
    vec4 sum=sampleAt(uv); float total=1.;
    // Combine adjacent integer taps with hardware bilinear interpolation.
    // Fixed 33 taps spread across a large radius left holes in thin strokes.
    // Cost follows the radius; a normal 16px halo needs only 17 texture reads.
    float radius=clamp(uRadius,0.,512.),sigma=max(radius/3.,.333333);
    for(int i=1;i<=512;i+=2) {
        float a=float(i);if(a>radius) break;
        float b=a+1.,wa=exp(-.5*a*a/(sigma*sigma));
        float wb=b<=radius ? exp(-.5*b*b/(sigma*sigma)) : 0.;
        float weight=wa+wb,offset=(a*wa+b*wb)/max(weight,1e-12);
        vec2 delta=axis*offset/uResolution;
        sum+=(sampleAt(uv-delta)+sampleAt(uv+delta))*weight;total+=2.*weight;
    }
    FragColor=sum/total;
#else
    vec4 original=texture(uOriginal,uv);
    vec3 light=sampleAt(uv).rgb;
    light=mix(vec3(dot(light,vec3(.2126,.7152,.0722))),light,clamp(uColourRetention,0.,1.));
    vec3 halo=light*uStrength*uTint;
    vec4 background=original*(1.-clamp(uGlowOnly,0.,1.));
    vec3 combined=background.rgb+halo;
    // Coverage must accommodate the SUM of source and emitted light. Using
    // max(source alpha, halo) clips Bloom away inside translucent white strokes.
    float a=max(background.a,clamp(max(combined.r,max(combined.g,combined.b)),0.,1.));
    vec4 lit=vec4(clamp(combined,vec3(0),vec3(a)),a);
    FragColor=mix(original,lit,clamp(uMix,0.,1.));
#endif
}
)GLSL"; }
inline const char* compositeShader() { return R"GLSL(#version 330 core
in vec3 vUV;
out vec4 FragColor;
uniform sampler2D uTexture,uDestination;
uniform int uBlend;
void main() {
    vec4 s=texture(uTexture,vUV.xy),d=texture(uDestination,vUV.xy);
    float a=s.a+d.a*(1.-s.a);
    vec3 c=s.rgb+d.rgb*(1.-s.a);
    if(uBlend==1) c=s.rgb+d.rgb;
    if(uBlend==2) c=s.rgb+d.rgb-s.rgb*d.rgb;
    if(uBlend==3) c=s.rgb*d.rgb+s.rgb*(1.-d.a)+d.rgb*(1.-s.a);
    FragColor=vec4(clamp(c,vec3(0),vec3(a)),a);
}
)GLSL"; }
}
