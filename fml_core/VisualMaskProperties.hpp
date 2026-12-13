#pragma once
#include "VisualMask.hpp"
#include <array>
#include <algorithm>
#include <cmath>

namespace fml::viz {
struct MaskPropertySpec {
    const char* name;
    float LayerMask::*member;
    float minimum,maximum,step;
    const char* format;
};
// Order matches the append-only LayerProperty mask range (23..29).
inline const std::array<MaskPropertySpec,7>& maskProperties() {
    static const std::array<MaskPropertySpec,7> specs{{
        {"Mask centre X",&LayerMask::centerX,0,1,.005f,"%.3f"},
        {"Mask centre Y",&LayerMask::centerY,0,1,.005f,"%.3f"},
        {"Mask width",&LayerMask::width,.01f,2,.005f,"%.3f"},
        {"Mask height",&LayerMask::height,.01f,2,.005f,"%.3f"},
        {"Mask rotation (degrees)",&LayerMask::rotation,-1000000,1000000,1,"%.2f"},
        {"Mask strength",&LayerMask::amount,0,1,.01f,"%.3f"},
        {"Mask feather (canvas px)",&LayerMask::feather,0,64,.1f,"%.2f"}
    }};
    return specs;
}
inline float boundedMaskProperty(int index,float value,float fallback) {
    const auto& p=maskProperties()[index];
    return std::clamp(std::isfinite(value)?value:fallback,p.minimum,p.maximum);
}
}
