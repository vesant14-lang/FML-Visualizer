#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
namespace fml::viz {
// Exact constant-gain baking only. Work on copies; reject the whole operation
// if a child would clip or if evaluating a dynamic gain would be necessary.
template<class Layer>
bool bakeStaticAudioGroup(const Layer& group,std::vector<Layer>& children,int volumeTrack) {
    if(!std::isfinite(group.volume))return false;
    const float gain=std::clamp(group.volume,0.f,2.f);
    for(const auto& child:children) {
        if(child.audioGroup || child.type!=decltype(child.type)::Audio ||
           !child.keys.empty() || !child.tracks[volumeTrack].keys.empty() ||
           !child.patternLinks.empty() || !child.parameterAudio.empty() || !std::isfinite(child.volume))return false;
        if(!group.audioMuted && std::clamp(child.volume,0.f,2.f)*gain>2.f)return false;
    }
    for(auto& child:children) {
        child.volume=group.audioMuted?0.f:std::clamp(child.volume,0.f,2.f)*gain;
        child.audioMuted=child.audioMuted || group.audioMuted;
    }
    return true;
}
}
