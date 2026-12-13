#pragma once
#include <algorithm>
namespace fml::viz {
inline float previewRenderFit(int quality,bool playing,float panelFit,int width,int height) {
    const float longest=float(std::max({1,width,height}));
    if(quality==4)return std::min(panelFit,(playing?640.f:1280.f)/longest);
    return std::min(1.f/(1<<(std::clamp(quality,1,3)-1)),4096.f/longest);
}
}
