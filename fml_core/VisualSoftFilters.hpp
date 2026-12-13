#pragma once
#include "CreativeFx.hpp"
#include <algorithm>

namespace fml::fx {
inline CreativePass normalizedBlurPass(float radius,float x,float y,float mix,float angle,float bias=0) {
    CreativePass p;
    if(!std::isfinite(radius) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(mix) ||
        !std::isfinite(angle) || !std::isfinite(bias) || radius<=0 || mix<=0 || (x<=0 && y<=0)) return p;
    p.type=CreativeType::Blur2D;p.mix=std::clamp(mix,0.f,1.f);
    p.params={{std::clamp(radius*x,0.f,160.f),std::clamp(radius*y,0.f,160.f),angle,std::clamp(bias,-1.f,1.f),0,0}};
    return p;
}
inline std::vector<CreativePass> softBlurPasses(float radius,float x,float y,float mix,float angle) {
    std::vector<CreativePass> passes;
    if(!std::isfinite(radius) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(mix) || !std::isfinite(angle) || radius<=0 || mix<=0) return passes;
    // Two weighted orthogonal kernels replace shifted copies of the sprite.
    // Reuse the tested premultiplied directional kernel in both output paths.
    for(int axis=0;axis<2;++axis) {
        const float reach=std::clamp(radius*(axis ? y : x),0.0f,160.0f);
        if(reach<=.0001f) continue;
        CreativePass p; p.type=CreativeType::DirectionalBlur; p.mix=std::clamp(mix,0.0f,1.0f);
        p.params={{reach,angle+axis*90,0,0,0,0}}; passes.push_back(p);
    }
    return passes;
}
inline CreativePass softGlowPass(float radius,float strength,float threshold,float knee,float spread,float mix,
                                std::array<float,3> color) {
    CreativePass p;
    if(!std::isfinite(radius) || !std::isfinite(strength) || !std::isfinite(threshold) || !std::isfinite(knee) ||
       !std::isfinite(spread) || !std::isfinite(mix) || radius<=0 || strength<=0 || mix<=0) return p;
    p.type=CreativeType::Bloom; p.mix=std::clamp(mix,0.0f,1.0f);
    p.params={{std::clamp(strength,0.0f,5.0f),std::clamp(radius*spread,.1f,160.0f),
               std::clamp(threshold,0.0f,1.0f),std::clamp(knee,.001f,1.0f),0,0}};
    for(int i=0;i<3;++i) p.color[i]=std::isfinite(color[i]) ? std::clamp(color[i],0.0f,1.0f) : 1;
    return p;
}
} // namespace fml::fx
