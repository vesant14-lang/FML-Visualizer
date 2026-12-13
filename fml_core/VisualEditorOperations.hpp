#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace fml::viz {
struct GapClip {int id;double start,end;bool locked=false;};
struct GapShift {int id;double delta;};
struct GapPlan {std::vector<GapShift> shifts;std::string error;};
// Caller supplies exactly one editorial lane, never an audio/visual bus.
// Overlapping intervals form one occupied block; only holes between blocks close.
inline GapPlan planCloseGaps(std::vector<GapClip> clips,double at,bool all) {
    GapPlan result;
    for(const auto& c:clips)if(!std::isfinite(c.start)||!std::isfinite(c.end)||c.start<0||c.end<=c.start) {
        result.error="The track contains an invalid clip range.";return result;
    }
    if(!std::isfinite(at)){result.error="Choose a valid gap position.";return result;}
    std::sort(clips.begin(),clips.end(),[](const auto& a,const auto& b){return a.start==b.start?a.id<b.id:a.start<b.start;});
    if(clips.empty())return result;
    double occupiedEnd=clips.front().end,removed=0;
    for(size_t i=1;i<clips.size();++i) {
        const auto& clip=clips[i];
        if(clip.start>occupiedEnd+.001) {
            if(all || (at>=occupiedEnd && at<=clip.start))removed+=clip.start-occupiedEnd;
        }
        if(removed>.001)result.shifts.push_back({clip.id,-removed});
        occupiedEnd=std::max(occupiedEnd,clip.end);
    }
    for(const auto& s:result.shifts)for(const auto& c:clips)if(s.id==c.id && c.locked) {
        result.shifts.clear();result.error="Unlock the affected clips, descendants and parent groups first.";return result;
    }
    return result;
}
inline double cutFrameTime(double at,double start,double end,double fps) {
    if(!std::isfinite(at)||!std::isfinite(fps)||fps<=0||!std::isfinite(start)||!std::isfinite(end)||end<=start)return -1;
    const double result=std::round(at*fps/1000.)*1000./fps;
    return result>start+1 && result<end-1?result:-1;
}
inline float editorFadeCurve(float t,int curve) {
    t=std::clamp(t,0.f,1.f);
    switch(curve){case 1:return t*t*(3-2*t);case 2:return t*t;case 3:return 1-(1-t)*(1-t);default:return t;}
}
struct OverviewRange {double start=0,end=1;};
inline OverviewRange overviewRange(double center,double span,double duration) {
    duration=std::isfinite(duration)?std::max(1.,duration):1.;
    span=std::isfinite(span)?std::clamp(span,1.,duration):duration;
    center=std::isfinite(center)?center:duration*.5;
    const double start=std::clamp(center-span*.5,0.,duration-span);return {start,start+span};
}
} // namespace fml::viz
