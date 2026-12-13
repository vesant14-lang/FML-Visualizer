#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace fml::viz {
struct PhaseLook {
    float blur=0,bloom=0,flash=0,chromatic=0;
    std::array<float,3> color{{1,.65f,.3f}};
};
struct MotionPhase {
    bool enabled=false,repeat=true;
    int preset=0,easing=1;
    float durationMs=600,delayMs=0,holdMs=150,restMs=500;
    // Relative to the existing transform. Never rewrites its keyframes.
    float x=0,y=0,scale=1,rotation=0,opacity=1;
    PhaseLook look;
};
struct ClipMotion {
    std::array<MotionPhase,3> phases;
    bool fixedEnvelope=false;
    float startMs=0,endMs=0;
    bool active() const {for(const auto& p:phases)if(p.enabled)return true;return false;}
};
struct ClipTransition {
    int type=0,sourceId=-1,easing=1; // none, dissolve, slide X, slide Y, zoom
    float durationMs=800;
    PhaseLook look;
};
inline float motionEase(float t,int curve) {
    t=std::clamp(t,0.f,1.f);
    switch(curve) {
    case 1:return t*t*(3-2*t);
    case 2:return t*t*t;
    case 3:return 1-std::pow(1-t,3.f);
    case 4:return .5f-.5f*std::cos(t*3.14159265359f);
    default:return t;
    }
}
struct MotionWindow {float start=0,inEnd=0,outStart=0,end=0,scale=1;};
inline MotionWindow motionWindow(const ClipMotion& c,float start,float end) {
    if(c.fixedEnvelope){start=c.startMs;end=c.endMs;}
    const float span=std::max(1.f,end-start);
    const auto& in=c.phases[0];const auto& out=c.phases[2];
    const float a=in.enabled ? in.delayMs+in.durationMs : 0,b=out.enabled ? out.delayMs+out.durationMs : 0;
    const float fit=a+b>span ? span/std::max(1.f,a+b) : 1.f;
    return {start,start+a*fit,end-b*fit,end,fit};
}
inline std::array<float,3> motionWeights(const ClipMotion& c,float start,float end,float at) {
    const auto w=motionWindow(c,start,end);std::array<float,3> result{};
    if(at<w.start || at>w.end)return result;
    if(c.phases[0].enabled) {const auto& p=c.phases[0];result[0]=1-motionEase((at-w.start-p.delayMs*w.scale)/std::max(.001f,p.durationMs*w.scale),p.easing);}
    if(c.phases[2].enabled) {const auto& p=c.phases[2];result[2]=motionEase((at-w.outStart)/std::max(.001f,p.durationMs*w.scale),p.easing);}
    const auto& p=c.phases[1];
    const float begin=w.inEnd+p.delayMs,span=w.outStart-begin;
    if(p.enabled && span>0 && at>=begin && at<w.outStart) {
        const float active=std::max(1.f,2*p.durationMs+p.holdMs),cycle=active+p.restMs;
        float t=at-begin;
        if(p.repeat)t=std::fmod(t,cycle);
        // Only the final cycle is shortened; it always returns to rest at exit.
        const float remaining=w.outStart-(at-t),fit=std::min(1.f,remaining/active);
        const float duration=std::max(.001f,p.durationMs*fit),hold=p.holdMs*fit;
        if(t<duration)result[1]=motionEase(t/duration,p.easing);
        else if(t<duration+hold)result[1]=1;
        else if(t<2*duration+hold)result[1]=1-motionEase((t-duration-hold)/duration,p.easing);
    }
    return result;
}
inline MotionPhase motionPreset(int preset,int part) {
    MotionPhase p;p.enabled=true;p.preset=preset;p.opacity=part==1 ? 1.f : 0.f;
    switch(preset) {
    case 1:p.x=-180;break;
    case 2:p.x=180;break;
    case 3:p.y=120;break;
    case 4:p.scale=.72f;break;
    case 5:p.scale=1.2f;break;
    case 6:p.rotation=-25;p.scale=.9f;break;
    case 7:p.look.blur=24;break;
    default:break;
    }
    if(part==1){p.durationMs=900;p.restMs=300;if(preset==0)p.opacity=.65f;}
    return p;
}
inline void freezeMotionEnvelope(ClipMotion& c,float start,float end) {
    if(c.active() && !c.fixedEnvelope){c.fixedEnvelope=true;c.startMs=start;c.endMs=end;}
}
}
