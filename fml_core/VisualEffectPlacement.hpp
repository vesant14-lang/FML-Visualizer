#pragma once
#include <algorithm>
#include <cmath>
#include <optional>
namespace fml::viz {
struct EffectPlacement {float start,end;};
// Clamp the insertion point first, then measure duration from that point.
// An invisible/out-of-document owner must not create an invalid effect.
inline std::optional<EffectPlacement> placeEffect(float requested,float ownerStart,float ownerEnd,float documentEnd,float duration=10000) {
    if(!std::isfinite(requested) || !std::isfinite(ownerStart) || !std::isfinite(ownerEnd) ||
       !std::isfinite(documentEnd) || !std::isfinite(duration) || duration<1) return {};
    const float low=std::max(0.f,ownerStart),high=std::min(ownerEnd,documentEnd);
    if(high-low<1) return {};
    const float start=std::clamp(requested,low,high-1);
    return EffectPlacement{start,std::min(high,start+duration)};
}
} // namespace fml::viz
