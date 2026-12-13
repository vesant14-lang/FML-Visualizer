#pragma once
#include "CreativeFx.hpp"
#include <algorithm>
namespace fml::viz {
inline const std::array<fx::CreativeParam,8>& textShapeParams() {
    static const std::array<fx::CreativeParam,8> values{{
        {"Text bend",0,-1,1,.005f},{"Text wave",0,-1,1,.005f},{"Wave cycles",1,.1f,6,.02f},
        {"Text skew X",0,-1,1,.005f},{"Text skew Y",0,-1,1,.005f},
        {"Perspective X",0,-.7f,.7f,.005f},{"Perspective Y",0,-.7f,.7f,.005f},
        {"Extrusion depth",0,0,80,.25f,"%.1f px"}}};return values;
}
inline std::array<float,2> textShapePoint(float u,float v,const std::array<float,8>& raw) {
    std::array<float,8> p{};for(int i=0;i<8;++i) {const auto& spec=textShapeParams()[i];p[i]=std::isfinite(raw[i]) ? std::clamp(raw[i],spec.min,spec.max) : spec.initial;}
    float x=u-.5f,y=v-.5f;
    y+=p[0]*3*(x*x-.25f)+p[1]*.3f*std::sin(x*6.2831853f*p[2]);
    const float skewX=x+y*p[3],skewY=y+x*p[4];
    const float distance=std::max(.25f,1+p[5]*x+p[6]*(v-.5f));
    return {{skewX/distance,skewY/distance}};
}
}
