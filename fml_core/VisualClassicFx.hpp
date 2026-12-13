#pragma once
#include "CreativeFx.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace fml::fx {
// Append-only editor slots 6..11; old files have no refined flag and keep
// their original parameters and appearance. Names go through UiText.
inline std::array<CreativeParam,3> classicDetails(int type) {
    switch(type) {
    case 0:return {{{"Organic movement",.75f,0,1,.01f},{"Noise seed",17,0,9999,1,"%.0f"},{"Camera roll",.3f,0,5,.01f,"%.2f deg"}}};
    case 1:return {{{"Pulse limit",.12f,.01f,.5f,.001f},{"Rotation",0,-180,180,.5f,"%.1f deg"},{}}};
    case 2:return {{{"Blur bias",0,-1,1,.01f},{},{}}};
    case 3:return {{{"Continuous spin",0,0,1,1,"%.0f"},{"Rotation centre X",0,-4000,4000,1,"%.0f px"},{"Rotation centre Y",0,-4000,4000,1,"%.0f px"}}};
    case 4:return {{{"Light duty",.5f,.05f,.95f,.01f},{"Edge softness",.35f,.01f,1,.01f},{"Irregularity",.25f,0,1,.01f}}};
    case 5:return {{{"Halo saturation",1,0,2,.01f},{},{}}};
    case 6:return {{{"Automatic reveal",0,0,1,1,"%.0f"},{"Starting zoom offset",0,-.9f,2,.005f},{"Reveal easing",1,0,1,.01f}}};
    case 7:return {{{"Flash radius",1.2f,.05f,3,.01f},{"Flash centre X",0,-4000,4000,1,"%.0f px"},{"Flash centre Y",0,-4000,4000,1,"%.0f px"}}};
    case 8:return {{{"Ring count",2,1,6,1,"%.0f"},{"Ring travel",.5f,.05f,2,.01f},{"Ring halo",.35f,0,1,.01f}}};
    case 9:return {{{"Emission angle",0,-180,180,.5f,"%.1f deg"},{"Emitter X",0,-4000,4000,1,"%.0f px"},{"Emitter Y",0,-4000,4000,1,"%.0f px"}}};
    case 10:return {{{"Colour grain",.1f,0,1,.01f},{"Protect highlights",.75f,0,1,.01f},{"Grain contrast",1,.1f,3,.01f}}};
    case 11:return {{{"Exposure",0,-4,4,.01f,"%+.2f stops"},{"Temperature",0,-1,1,.01f},{"Tint balance",0,-1,1,.01f}}};
    case 12:return {{{"Clear radius",.35f,.05f,1,.01f},{"Roundness",.5f,0,1,.01f},{"Vignette tint",0,0,1,.01f}}};
    case 13:return {{{"Radial RGB",.7f,0,1,.01f},{"Edge falloff",1.5f,.1f,5,.01f},{"RGB angle",0,-180,180,.5f,"%.1f deg"}}};
    case 14:return {{{"Screen curvature",.05f,0,.4f,.005f},{"Phosphor mask",.15f,0,1,.01f},{"Line softness",.5f,.05f,1,.01f}}};
    case 15:return {{{"Affected bands",.18f,.01f,1,.01f},{"Glitch RGB",.25f,0,1,.01f},{"Transition softness",.5f,0,1,.01f}}};
    case 16:return {{{"Average blocks",1,0,1,.01f},{"Colour levels",32,2,256,1,"%.0f"},{"Dither",.15f,0,1,.01f}}};
    case 17:return {{{"Reverse reflection",0,0,1,1,"%.0f"},{"Mirror angle",0,-180,180,.5f,"%.1f deg"},{"Repeat edges",1,0,1,1,"%.0f"}}};
    case 18:return {{{"Trail half-life",.18f,.02f,3,.01f,"%.2f s"},{"Trail drift X",0,-60,60,.2f,"%.1f px/s"},{"Trail drift Y",0,-60,60,.2f,"%.1f px/s"}}};
    default:return {};
    }
}
inline float smoothUnit(float t) {t=std::clamp(t,0.f,1.f);return t*t*(3-2*t);}
inline float classicClipGain(double at,double start,double end,float mix,float in,float out) {
    if(!std::isfinite(at) || !std::isfinite(start) || !std::isfinite(end) || !std::isfinite(mix) || !std::isfinite(in) || !std::isfinite(out) || at<start || at>=end) return 0;
    return std::clamp(mix,0.f,1.f)*(in<=0 ? 1 : smoothUnit(static_cast<float>((at-start)/in)))*(out<=0 ? 1 : smoothUnit(static_cast<float>((end-at)/out)));
}
inline float organicNoise(double time,int seed) {
    if(!std::isfinite(time)) return 0;
    const auto hash=[](uint32_t n){n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;n^=n>>16;return (n&65535u)/32767.5f-1;};
    const double t=std::floor(time);const float f=smoothUnit(static_cast<float>(time-t));
    const uint32_t cell=static_cast<uint32_t>(static_cast<int64_t>(t));
    return hash(cell+static_cast<uint32_t>(seed))*(1-f)+hash(cell+1+static_cast<uint32_t>(seed))*f;
}
}
