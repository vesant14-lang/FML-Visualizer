#pragma once
namespace fml::fx {
// Original FML kernels. Inputs/outputs are premultiplied; outside is transparent.
inline const char* creative50ShaderBody() { return R"GLSL(
in vec3 vUV;
in vec4 vColor;
out vec4 fragColor;
uniform sampler2D uTexture;
uniform vec2 uResolution;
uniform float uCreativeMix,uCreativeScale;
uniform float uCP0,uCP1,uCP2,uCP3,uCP4,uCP5;
uniform vec3 uCreativeColor;
const float PI=3.14159265359;
vec4 sampleSafe(vec2 p){if(any(lessThan(p,vec2(0)))||any(greaterThan(p,vec2(1))))return vec4(0);return texture(uTexture,p);}
vec3 rgbHsv(vec3 c){vec4 K=vec4(0,-1./3.,2./3.,-1);vec4 p=mix(vec4(c.bg,K.wz),vec4(c.gb,K.xy),step(c.b,c.g));vec4 q=mix(vec4(p.xyw,c.r),vec4(c.r,p.yzx),step(p.x,c.r));float d=q.x-min(q.w,q.y);return vec3(abs(q.z+(q.w-q.y)/(6.*d+1e-8)),d/(q.x+1e-8),q.x);}
vec3 hsvRgb(vec3 c){vec3 p=abs(fract(c.xxx+vec3(0,2./3.,1./3.))*6.-3.);return c.z*mix(vec3(1),clamp(p-1.,0.,1.),c.y);}
float lum(vec3 c){return dot(c,vec3(.2126,.7152,.0722));}
void main(){
 vec2 uv=vUV.xy/vUV.z;
 vec4 base=sampleSafe(uv), result=base;
 vec2 px=max(.001,uCreativeScale)/max(uResolution,vec2(1));
#if FX_TYPE == 31
 vec2 offset=vec2(cos(radians(uCP1)),-sin(radians(uCP1)))*uCP0*px;
 float a=0.,total=0.;
 // Gaussian disk with a small alpha dilation at each tap. Bounded 125 taps.
 for(int i=0;i<25;++i){float r=sqrt(float(i)/24.);float t=float(i)*2.39996323;vec2 q=uv-offset+vec2(cos(t),sin(t))*r*uCP2*px*2.;float v=sampleSafe(q).a;
  if(uCP3>0.)for(int j=0;j<4;++j){float angle=float(j)*PI*.5;v=max(v,sampleSafe(q+vec2(cos(angle),sin(angle))*uCP3*px).a);}
  float w=exp(-2.*r*r);a+=v*w;total+=w;}
 a=clamp(a/max(total,.001)*uCP4,0.,1.);
 vec4 shadow=vec4(uCreativeColor*a,a);
 result=mix(base+shadow*(1.-base.a),shadow,clamp(uCP5,0.,1.));
#elif FX_TYPE == 32
 vec3 rgb=base.rgb/max(base.a,1e-8),hsv=rgbHsv(rgb);
 float dist=abs(fract(hsv.x-uCP3/360.+.5)-.5)*360.;
 float mask=uCP4>=179.99?1.:1.-smoothstep(uCP4,uCP4+max(.1,uCP5),dist);
 hsv.x=fract(hsv.x+uCP0/360.);hsv.y=clamp(hsv.y*uCP1,0.,1.);hsv.z=clamp(hsv.z*uCP2,0.,1.);
 result.rgb=mix(rgb,hsvRgb(hsv),mask)*base.a;
#elif FX_TYPE == 33
 vec2 dir=vec2(cos(radians(uCP1)),-sin(radians(uCP1)))*uCP0*px;
 vec4 carried=base;float best=lum(base.rgb);
 for(int i=1;i<=24;++i){float t=float(i)/24.;vec4 s=sampleSafe(uv-dir*t);float weight=pow(max(0.,1.-t),mix(5.,.15,clamp(uCP2,0.,1.)));float score=lum(s.rgb)*weight;
  if(score>best){best=score;carried=s*weight;}}
 result=mix(carried,base,clamp(uCP3,0.,1.));
#elif FX_TYPE == 34
 vec3 rays=vec3(0);int arms=clamp(int(round(uCP3)),2,8);
 for(int j=0;j<8;++j){if(j>=arms)break;float angle=radians(uCP4)+float(j)*2.*PI/float(arms);vec2 dir=vec2(cos(angle),sin(angle))*px*uCP1;
  for(int i=1;i<=12;++i){float t=float(i)/12.;vec4 s=sampleSafe(uv+dir*t);vec3 rgb=s.rgb/max(s.a,1e-8);float gate=smoothstep(uCP2,min(1.001,uCP2+.1),lum(rgb));rays+=s.rgb*gate*pow(1.-t,uCP5);}}
 rays*=uCreativeColor*uCP0/float(arms*3)*(uCP1>0.?1.:0.);
 float a=max(base.a,clamp(max(rays.r,max(rays.g,rays.b)),0.,1.));
 result=vec4(min(vec3(a),base.rgb+rays),a);
#endif
 result.a=clamp(result.a,0.,1.);result.rgb=clamp(result.rgb,vec3(0),vec3(result.a));
 fragColor=mix(base,result,clamp(uCreativeMix,0.,1.))*vColor;
}
)GLSL"; }
}
