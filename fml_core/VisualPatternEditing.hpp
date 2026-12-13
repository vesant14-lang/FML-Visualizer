#pragma once
#include "VisualPatterns.hpp"
#include <unordered_set>

namespace fml::viz {
inline std::vector<PatternEvent> selectedPatternEvents(const Pattern& p,const std::vector<int>& ids) {
    const std::unordered_set<int> selected(ids.begin(),ids.end());
    std::vector<PatternEvent> out;
    for(const auto& e:p.events) if(selected.count(e.id)) out.push_back(e);
    return out;
}
// Collective clamping preserves relative timing/rows at both edges of a cycle.
inline bool movePatternEvents(Pattern& p,const std::vector<int>& ids,double deltaMs,int deltaLane=0) {
    if(!std::isfinite(deltaMs) || p.lanes.empty()) return false;
    const auto selected=selectedPatternEvents(p,ids); if(selected.empty()) return false;
    double first=p.lengthMs,right=p.lengthMs; int low=static_cast<int>(p.lanes.size()),high=0;
    for(const auto& e:selected) {
        first=std::min(first,e.atMs);
        right=std::min(right,e.durationMs>0 ? p.lengthMs-e.atMs-e.durationMs : std::nextafter(p.lengthMs,0.0)-e.atMs);
        low=std::min(low,e.lane); high=std::max(high,e.lane);
    }
    deltaMs=std::clamp(deltaMs,-first,std::max(-first,right));
    deltaLane=std::clamp(deltaLane,-low,static_cast<int>(p.lanes.size())-1-high);
    if(deltaMs==0 && deltaLane==0) return false;
    const std::unordered_set<int> chosen(ids.begin(),ids.end());
    for(auto& e:p.events) if(chosen.count(e.id)) { e.atMs+=deltaMs; e.lane+=deltaLane; }
    PatternProject::sortEvents(p); return true;
}
inline bool scalePatternEvents(Pattern& p,const std::vector<int>& ids,double factor) {
    if(!std::isfinite(factor) || factor<.01 || factor>100 || factor==1) return false;
    const auto selected=selectedPatternEvents(p,ids); if(selected.empty()) return false;
    double first=p.lengthMs;
    for(const auto& e:selected) first=std::min(first,e.atMs);
    for(const auto& e:selected)
        if(first+(e.atMs-first)*factor>=p.lengthMs || first+(e.atMs+e.durationMs-first)*factor>p.lengthMs) return false;
    const std::unordered_set<int> chosen(ids.begin(),ids.end());
    for(auto& e:p.events) if(chosen.count(e.id)) { e.atMs=first+(e.atMs-first)*factor; e.durationMs*=factor; }
    PatternProject::sortEvents(p); return true;
}
inline bool quantizePatternEvents(Pattern& p,const std::vector<int>& ids,double step) {
    if(!std::isfinite(step) || step<=0) return false;
    const std::unordered_set<int> chosen(ids.begin(),ids.end()); bool changed=false;
    for(auto& e:p.events) if(chosen.count(e.id)) {
        const double next=std::clamp(std::round(e.atMs/step)*step,0.0,std::max(0.0,p.lengthMs-std::max(.001,e.durationMs)));
        changed|=next!=e.atMs; e.atMs=next;
    }
    PatternProject::sortEvents(p); return changed;
}
inline std::vector<PatternEvent> copyPatternEvents(const Pattern& p,const std::vector<int>& ids) {
    auto result=selectedPatternEvents(p,ids); if(result.empty()) return result;
    double first=p.lengthMs; int lane=static_cast<int>(p.lanes.size());
    for(const auto& e:result) { first=std::min(first,e.atMs); lane=std::min(lane,e.lane); }
    for(auto& e:result) { e.id=0; e.atMs-=first; e.lane-=lane; }
    return result;
}
// All-or-nothing paste, including malformed clipboard input and capacity limits.
inline std::vector<int> pastePatternEvents(PatternProject& project,int patternId,
        const std::vector<PatternEvent>& clipboard,double atMs,int lane) {
    auto* p=project.pattern(patternId); std::vector<int> ids;
    if(!p || clipboard.empty() || !std::isfinite(atMs) || atMs<0 || lane<0 ||
        lane>=static_cast<int>(p->lanes.size()) || project.eventCount()>100000 || clipboard.size()>100000-project.eventCount() ||
        project.nextId<1 || project.nextId>=1000000000 || clipboard.size()>=static_cast<size_t>(1000000000-project.nextId)) return ids;
    for(const auto& e:clipboard) if(!std::isfinite(e.atMs) || !std::isfinite(e.durationMs) || !std::isfinite(e.velocity) ||
        e.atMs<0 || e.durationMs<0 || e.velocity<0 || e.velocity>1 || e.lane<0 ||
        e.lane>=static_cast<int>(p->lanes.size())-lane || atMs+e.atMs>=p->lengthMs ||
        atMs+e.atMs+e.durationMs>p->lengthMs) return ids;
    const auto source=clipboard; // Also safe when the caller passes this pattern's own events.
    ids.reserve(source.size()); p->events.reserve(p->events.size()+source.size());
    for(auto e:source) { e.id=project.nextId++; e.atMs+=atMs; e.lane+=lane; ids.push_back(e.id); p->events.push_back(e); }
    PatternProject::sortEvents(*p); return ids;
}
} // namespace fml::viz
