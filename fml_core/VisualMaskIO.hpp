#pragma once
#include "VisualMask.hpp"
#include "../../third_party/json.hpp"
#include <algorithm>
#include <cmath>
namespace fml::viz {
inline nlohmann::json maskJson(const LayerMask& m) {
    return {{"mode",m.mode},{"sourceId",m.sourceId},{"inverted",m.inverted},
        {"feather",m.feather},{"amount",m.amount},{"centerX",m.centerX},{"centerY",m.centerY},
        {"width",m.width},{"height",m.height},{"rotation",m.rotation}};
}
inline LayerMask loadMask(const nlohmann::json& j) {
    LayerMask m;if(!j.is_object())return m;
    m.mode=std::clamp(j.value("mode",0),0,4);m.sourceId=j.value("sourceId",-1);m.inverted=j.value("inverted",false);
    const auto value=[&](const char* key,float fallback,float low,float high) {
        const auto it=j.find(key);if(it==j.end() || !it->is_number())return fallback;
        const float v=it->get<float>();return std::isfinite(v) ? std::clamp(v,low,high) : fallback;
    };
    m.feather=value("feather",0,0,64);m.amount=value("amount",1,0,1);
    m.centerX=value("centerX",.5f,0,1);m.centerY=value("centerY",.5f,0,1);
    m.width=value("width",.7f,.01f,2);m.height=value("height",.7f,.01f,2);
    m.rotation=value("rotation",0,-1000000,1000000);return m;
}
}
