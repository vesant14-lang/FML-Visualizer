#pragma once
#include "VisualPatterns.hpp"
#include <unordered_set>

namespace fml::viz {
inline int patternTrackRow(const PatternProject& project,int id) {
    const auto it=std::find_if(project.tracks.begin(),project.tracks.end(),[&](const auto& t){return t.id==id;});
    return it==project.tracks.end() ? -1 : static_cast<int>(it-project.tracks.begin());
}
inline bool movePatternClips(PatternProject& project,const std::vector<PatternClip>& before,double delta,int rows) {
    if(before.empty() || !std::isfinite(delta)) return false;
    double low=-PatternProject::maxTimeMs,high=PatternProject::maxTimeMs;
    int rowLow=-static_cast<int>(project.tracks.size()),rowHigh=static_cast<int>(project.tracks.size());
    std::unordered_set<int> ids;
    for(const auto& c:before) {
        const int row=patternTrackRow(project,c.trackId);
        if(!project.clip(c.id) || row<0 || !ids.insert(c.id).second || !std::isfinite(c.startMs) ||
           !std::isfinite(c.lengthMs) || c.startMs<0 || c.lengthMs<1 || c.startMs+c.lengthMs>PatternProject::maxTimeMs) return false;
        low=std::max(low,-c.startMs);high=std::min(high,PatternProject::maxTimeMs-c.startMs-c.lengthMs);
        rowLow=std::max(rowLow,-row);rowHigh=std::min(rowHigh,static_cast<int>(project.tracks.size())-row-1);
    }
    delta=std::clamp(delta,low,high);rows=std::clamp(rows,rowLow,rowHigh);
    bool changed=false;
    for(const auto& c:before) {
        auto* target=project.clip(c.id);
        const int track=project.tracks[patternTrackRow(project,c.trackId)+rows].id;
        changed|=target->startMs!=c.startMs+delta || target->trackId!=track;
        target->startMs=c.startMs+delta;target->trackId=track;
    }
    return changed;
}
inline std::vector<int> pastePatternClips(PatternProject& project,const std::vector<PatternClip>& source,double at) {
    if(source.empty() || !std::isfinite(at) || at<0 || project.clips.size()+source.size()>4096) return {};
    const auto copies=source;
    double first=PatternProject::maxTimeMs;
    for(const auto& c:copies) {
        if(!project.pattern(c.patternId) || !project.track(c.trackId) || !std::isfinite(c.startMs) ||
            !std::isfinite(c.lengthMs) || !std::isfinite(c.timeScale) || !std::isfinite(c.velocity) ||
            c.startMs<0 || c.lengthMs<1 || c.timeScale<=0 || c.velocity<0 || c.velocity>1) return {};
        first=std::min(first,c.startMs);
    }
    for(const auto& c:copies) if(at+c.startMs-first+c.lengthMs>PatternProject::maxTimeMs) return {};
    std::vector<int> result;
    for(auto c:copies) {c.id=project.nextId++;c.startMs=at+c.startMs-first;project.clips.push_back(c);result.push_back(c.id);}
    return result;
}
}
