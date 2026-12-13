#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace fml::viz {
struct PlacementSnap { float value=0, guide=0; bool snapped=false; };
// Attraction is measured in screen pixels and only applied near a target.
// Always pass the free pointer position, never the previous snapped result.
inline PlacementSnap snapPlacement(float freeValue,float zoom,float pixels,
        const std::vector<float>& guides,bool grid=false,float step=16) {
    PlacementSnap out{freeValue,0,false};
    if (!std::isfinite(freeValue) || !std::isfinite(zoom) || !std::isfinite(pixels) || zoom<=0 || pixels<=0) return out;
    float best=pixels/zoom;
    for (float target : guides) {
        if (!std::isfinite(target)) continue;
        const float distance=std::abs(freeValue-target);
        if (distance<=best && (!out.snapped || distance<best)) { out={target,target,true}; best=distance; }
    }
    if (!out.snapped && grid && std::isfinite(step) && step>0) {
        const float target=std::round(freeValue/step)*step;
        if (std::abs(freeValue-target)<=best) out={target,target,true};
    }
    return out;
}
// The returned value is a translation, not an absolute pivot. Edge/centre
// anchors share one best candidate so a large object does not jump twice.
inline PlacementSnap snapBounds(const std::vector<float>& anchors,float zoom,float pixels,
        const std::vector<float>& guides,bool grid=false,float step=16) {
    PlacementSnap result{0,0,false};
    float distance=std::numeric_limits<float>::max();
    for (float anchor:anchors) {
        const auto candidate=snapPlacement(anchor,zoom,pixels,guides,grid,step);
        const float delta=candidate.value-anchor;
        if (candidate.snapped && std::abs(delta)<distance) {
            result={delta,candidate.guide,true}; distance=std::abs(delta);
        }
    }
    return result;
}
} // namespace fml::viz
