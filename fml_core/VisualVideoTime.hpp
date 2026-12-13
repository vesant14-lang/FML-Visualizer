#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
namespace fml::viz {
struct VideoRateKey {double atMs=0;float rate=1;int easing=0;};
struct VideoTimeCue {double atMs=0,sourceMs=0;std::string name;};
struct VideoTime {
    bool enabled=false;
    int mode=0; // play, segment loop, freeze
    double anchorMs=0,sourceMs=0,inMs=0,outMs=0,freezeMs=0;
    float rate=1;
    std::vector<VideoRateKey> keys;
    std::vector<VideoTimeCue> cues;
};
inline double videoRateEase(double t,int mode) {
    t=std::clamp(t,0.,1.);
    switch(mode){case 1:return t*t*(3-2*t);case 2:return t*t*t;case 3:return 1-std::pow(1-t,3);case 4:return 0;default:return t;}
}
inline double videoRateEaseIntegral(double t,int mode) {
    t=std::clamp(t,0.,1.);
    switch(mode){case 1:return t*t*t-.5*t*t*t*t;case 2:return .25*t*t*t*t;case 3:return 1.5*t*t-t*t*t+.25*t*t*t*t;case 4:return 0;default:return .5*t*t;}
}
inline double videoRateAt(const VideoTime& v,double t) {
    if(v.keys.empty())return std::clamp(double(v.rate),-8.,8.);
    const auto b=std::upper_bound(v.keys.begin(),v.keys.end(),t,[](double at,const VideoRateKey& k){return at<k.atMs;});
    if(b==v.keys.begin())return b->rate;
    if(b==v.keys.end())return v.keys.back().rate;
    const auto& a=*(b-1);const double f=(t-a.atMs)/std::max(.001,b->atMs-a.atMs);
    return a.rate+(b->rate-a.rate)*videoRateEase(f,a.easing);
}
inline double videoRateIntegral(const VideoTime& v,double from,double to) {
    if(to<from)return -videoRateIntegral(v,to,from);
    if(v.keys.empty())return (to-from)*std::clamp(double(v.rate),-8.,8.);
    double result=0,previous=from;
    if(previous<v.keys.front().atMs){const double end=std::min(to,v.keys.front().atMs);result+=(end-previous)*v.keys.front().rate;previous=end;}
    for(size_t i=0;i+1<v.keys.size() && previous<to;++i) {
        const auto& a=v.keys[i];const auto& b=v.keys[i+1];
        const double start=std::max(previous,a.atMs),end=std::min(to,b.atMs),span=b.atMs-a.atMs;
        if(end<=start || span<=0)continue;
        result+=a.rate*(end-start)+(b.rate-a.rate)*span*(videoRateEaseIntegral((end-a.atMs)/span,a.easing)-videoRateEaseIntegral((start-a.atMs)/span,a.easing));previous=end;
    }
    if(previous<to)result+=(to-previous)*v.keys.back().rate;
    return result;
}
inline double videoTimeAt(const VideoTime& v,double at,double duration) {
    const double low=std::max(0.,v.inMs);
    if(v.outMs>0 && v.outMs<=low)return -1;
    const double high=v.outMs>low ? (duration>0 ? std::min(v.outMs,duration):v.outMs):duration;
    if(high>0 && high<=low)return -1;
    if(v.mode==2)return std::clamp(v.freezeMs,low,high>0?std::max(low,high-.01):std::max(low,v.freezeMs));
    double anchor=v.anchorMs,source=v.sourceMs;
    for(const auto& cue:v.cues)if(cue.atMs<=at){anchor=cue.atMs;source=cue.sourceMs;}else break;
    double time=source+videoRateIntegral(v,anchor,at);
    if(v.mode==1 && high>low) {const double span=high-low;time=low+std::fmod(std::fmod(time-low,span)+span,span);}
    if(!std::isfinite(time) || time<low || (high>0 && time>=high))return -1;
    return time;
}
inline bool videoTimeConfigured(const VideoTime& v) {
    return v.enabled || v.mode!=0 || v.rate!=1 || !v.keys.empty() || !v.cues.empty() ||
        v.anchorMs!=0 || v.sourceMs!=0 || v.inMs!=0 || v.outMs!=0 || v.freezeMs!=0;
}
inline void shiftVideoTime(VideoTime& v,double delta) {
    if(!videoTimeConfigured(v))return;
    v.anchorMs+=delta;for(auto& k:v.keys)k.atMs+=delta;for(auto& c:v.cues)c.atMs+=delta;
}
}
