#pragma once
#include "VisualPatterns.hpp"
#include <queue>
namespace fml::viz {
// One backwards stream per placed clip. Retains simultaneous notes and overlapping
// clips without expanding loops proportional to song duration.
inline std::vector<PatternHit> particlePatternHits(const PatternProject& project,int id,int lane,double from,double to) {
    std::vector<PatternHit> result;
    const auto* pattern=project.pattern(id);
    if(!pattern || !std::isfinite(from) || !std::isfinite(to) || from>to ||
        !std::isfinite(pattern->lengthMs) || pattern->lengthMs<=0) return result;
    std::vector<const PatternEvent*> events;
    for(const auto& event:pattern->events)
        if(std::isfinite(event.atMs) && event.atMs>=0 && event.atMs<pattern->lengthMs &&
            std::isfinite(event.velocity) && event.velocity>0 && (lane<0 || lane==event.lane)) events.push_back(&event);
    if(events.empty()) return result;
    std::stable_sort(events.begin(),events.end(),[](auto a,auto b){return a->atMs<b->atMs;});
    struct Stream {const PatternClip* clip;double cycle,at;int index;};
    const auto earlier=[](const Stream& a,const Stream& b){return a.at!=b.at ? a.at<b.at :
        a.clip->id!=b.clip->id ? a.clip->id<b.clip->id : a.index<b.index;};
    std::priority_queue<Stream,std::vector<Stream>,decltype(earlier)> queue(earlier);
    for(const auto& clip:project.clips) {
        const auto* track=project.track(clip.trackId);
        if(clip.patternId!=id || !track || !track->enabled || !std::isfinite(clip.startMs) ||
            !std::isfinite(clip.lengthMs) || !std::isfinite(clip.timeScale) || !std::isfinite(clip.velocity) ||
            clip.lengthMs<=0 || clip.timeScale<=0 || clip.velocity<=0 || clip.startMs>to) continue;
        const double source=std::min(to-clip.startMs,std::nextafter(clip.lengthMs,0.))/clip.timeScale;
        if(!std::isfinite(source)) continue;
        double cycle=clip.loop ? std::floor(source/pattern->lengthMs) : 0;
        const double local=clip.loop ? source-cycle*pattern->lengthMs : source;
        int index=int(std::upper_bound(events.begin(),events.end(),local,
            [](double at,const PatternEvent* event){return at<event->atMs;})-events.begin())-1;
        if(index<0 && clip.loop) {--cycle;index=int(events.size())-1;}
        if(index<0 || cycle<0) continue;
        const double at=clip.startMs+(cycle*pattern->lengthMs+events[index]->atMs)*clip.timeScale;
        if(at>=from && at<=to && at<clip.startMs+clip.lengthMs) queue.push({&clip,cycle,at,index});
    }
    while(!queue.empty() && result.size()<2048) {
        auto stream=queue.top();queue.pop();const auto& event=*events[stream.index];
        result.push_back({true,stream.at,event.durationMs*stream.clip->timeScale,
            std::clamp(event.velocity*stream.clip->velocity,0.f,1.f),event.id,stream.clip->id});
        if(--stream.index<0) {
            if(!stream.clip->loop || stream.cycle<1) continue;
            --stream.cycle;stream.index=int(events.size())-1;
        }
        const double at=stream.clip->startMs+(stream.cycle*pattern->lengthMs+events[stream.index]->atMs)*stream.clip->timeScale;
        if(at>=from && at<=stream.at) {stream.at=at;queue.push(stream);}
    }
    return result;
}
}
