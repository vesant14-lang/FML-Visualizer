#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace fml::viz {
// Transfer a constant, integer-pixel translation, not a raster prerender.
// No mutation until every child passes: losing the group's intermediate canvas
// must not reveal pixels previously clipped by it or remove an effect boundary.
template<class Layer>
bool bakeStaticGroupTranslation(const Layer& group,std::vector<Layer>& children,
                                int canvasWidth,int canvasHeight) {
    const float dx=group.x-canvasWidth*.5f,dy=group.y-canvasHeight*.5f;
    if(canvasWidth<=0 || canvasHeight<=0 || !std::isfinite(dx) || !std::isfinite(dy) ||
       dx!=std::round(dx) || dy!=std::round(dy) || group.scaleX!=1 || group.scaleY!=1 ||
       group.rotation!=0 || group.opacity!=1 || children.empty())return false;
    for(const auto& child:children) {
        if(child.type!=decltype(child.type)::Image || child.source.empty() ||
           child.canvasAnchor!=0 || child.blend!=decltype(child.blend)::Normal ||
           !child.keys.empty() || !child.effects.empty() || !child.parameterAudio.empty() ||
           !child.patternLinks.empty() || child.mask.mode || child.maskOnly ||
           child.clipMotion.active() || child.transition.type ||
           child.tiltX!=0 || child.tiltY!=0 || child.depth!=0 ||
           std::any_of(child.tracks.begin(),child.tracks.end(),[](const auto& t){return !t.keys.empty();}))return false;
        for(float value:{child.x,child.y,child.naturalWidth,child.naturalHeight,child.scaleX,child.scaleY,child.rotation})
            if(!std::isfinite(value))return false;
        if(child.naturalWidth<=0 || child.naturalHeight<=0)return false;
        const float fit=child.autoFit ? std::min(canvasWidth/child.naturalWidth,canvasHeight/child.naturalHeight) : 1.f;
        const float halfW=child.naturalWidth*std::abs(child.scaleX)*fit*.5f;
        const float halfH=child.naturalHeight*std::abs(child.scaleY)*fit*.5f;
        const float angle=child.rotation*.01745329252f;
        const float radiusX=std::abs(std::cos(angle))*halfW+std::abs(std::sin(angle))*halfH;
        const float radiusY=std::abs(std::sin(angle))*halfW+std::abs(std::cos(angle))*halfH;
        // Check both canvases, with a small filtering/antialiasing margin.
        for(int moved=0;moved<2;++moved) {
            const float x=child.x+moved*dx,y=child.y+moved*dy;
            if(!std::isfinite(radiusX) || !std::isfinite(radiusY) ||
               x-radiusX<2 || x+radiusX>canvasWidth-2 ||
               y-radiusY<2 || y+radiusY>canvasHeight-2)return false;
        }
    }
    for(auto& child:children){child.x+=dx;child.y+=dy;}
    return true;
}
}
