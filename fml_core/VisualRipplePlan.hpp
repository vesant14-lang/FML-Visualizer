#pragma once
#include "VisualEditorOperations.hpp"
namespace fml::viz {
// The caller supplies one physical lane, never a rendering/audio channel.
inline GapPlan planRipple(const std::vector<GapClip>& clips,int owner,double pivot,double delta) {
    GapPlan result;
    if(!std::isfinite(pivot)||!std::isfinite(delta)){result.error="Invalid ripple interval.";return result;}
    if(std::abs(delta)<.001)return result;
    for(const auto& c:clips) {
        if(c.id==owner || c.end<=pivot+.001)continue;
        if(c.start<pivot-.001){result.error="Ripple crosses an overlapping clip. Resolve the overlap or disable ripple.";result.shifts.clear();return result;}
        if(c.locked){result.error="Unlock affected clips, descendants and parent groups before ripple editing.";result.shifts.clear();return result;}
        if(c.start+delta<0 || !std::isfinite(c.end+delta)){result.error="Ripple would move a clip before the timeline.";result.shifts.clear();return result;}
        result.shifts.push_back({c.id,delta});
    }
    return result;
}
}
