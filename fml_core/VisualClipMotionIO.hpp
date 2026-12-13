#pragma once
#include "VisualClipMotion.hpp"
#include "VisualControlIO.hpp"
namespace fml::viz {
inline nlohmann::json phaseLookJson(const PhaseLook& p) {return {{"blur",p.blur},{"bloom",p.bloom},{"flash",p.flash},{"chromatic",p.chromatic},{"color",p.color}};}
inline PhaseLook loadPhaseLook(const nlohmann::json& j) {
    PhaseLook p;if(!j.is_object())return p;
    p.blur=float(controlNumber(j,"blur",0,0,80));p.bloom=float(controlNumber(j,"bloom",0,0,3));
    p.flash=float(controlNumber(j,"flash",0,0,1));p.chromatic=float(controlNumber(j,"chromatic",0,0,40));
    if(j.contains("color") && j["color"].is_array() && j["color"].size()==3)
        for(int i=0;i<3;++i)if(j["color"][i].is_number()){float v=j["color"][i].get<float>();p.color[i]=std::isfinite(v)?std::clamp(v,0.f,1.f):1;}
    return p;
}
inline nlohmann::json clipMotionJson(const ClipMotion& c) {
    nlohmann::json j={{"fixedEnvelope",c.fixedEnvelope},{"startMs",c.startMs},{"endMs",c.endMs},{"phases",nlohmann::json::array()}};
    for(const auto& p:c.phases)j["phases"].push_back({{"enabled",p.enabled},{"repeat",p.repeat},{"preset",p.preset},{"easing",p.easing},
        {"durationMs",p.durationMs},{"delayMs",p.delayMs},{"holdMs",p.holdMs},{"restMs",p.restMs},
        {"x",p.x},{"y",p.y},{"scale",p.scale},{"rotation",p.rotation},{"opacity",p.opacity},{"look",phaseLookJson(p.look)}});
    return j;
}
inline ClipMotion loadClipMotion(const nlohmann::json& j) {
    ClipMotion c;if(!j.is_object())return c;
    c.fixedEnvelope=j.value("fixedEnvelope",false);
    c.startMs=float(controlNumber(j,"startMs",0,-86400000,86400000));c.endMs=float(controlNumber(j,"endMs",0,c.startMs,86400000));
    if(c.endMs<=c.startMs)c.fixedEnvelope=false;
    if(!j.contains("phases") || !j["phases"].is_array())return c;
    for(size_t i=0;i<std::min(size_t(3),j["phases"].size());++i) {
        auto& p=c.phases[i];const auto& a=j["phases"][i];if(!a.is_object())continue;
        p.enabled=a.value("enabled",false);p.repeat=a.value("repeat",true);
        p.preset=int(controlNumber(a,"preset",0,0,7));p.easing=int(controlNumber(a,"easing",1,0,4));
        p.durationMs=float(controlNumber(a,"durationMs",600,1,600000));p.delayMs=float(controlNumber(a,"delayMs",0,0,600000));
        p.holdMs=float(controlNumber(a,"holdMs",150,0,600000));p.restMs=float(controlNumber(a,"restMs",500,0,600000));
        p.x=float(controlNumber(a,"x",0,-100000,100000));p.y=float(controlNumber(a,"y",0,-100000,100000));
        p.scale=float(controlNumber(a,"scale",1,.01,20));p.rotation=float(controlNumber(a,"rotation",0,-1000000,1000000));
        p.opacity=float(controlNumber(a,"opacity",1,0,1));p.look=loadPhaseLook(a.value("look",nlohmann::json::object()));
    }return c;
}
inline nlohmann::json clipTransitionJson(const ClipTransition& t) {return {{"type",t.type},{"sourceId",t.sourceId},{"easing",t.easing},{"durationMs",t.durationMs},{"look",phaseLookJson(t.look)}};}
inline ClipTransition loadClipTransition(const nlohmann::json& j) {
    ClipTransition t;if(!j.is_object())return t;
    t.type=int(controlNumber(j,"type",0,0,4));t.sourceId=int(controlNumber(j,"sourceId",-1,-1,2147483646));
    t.easing=int(controlNumber(j,"easing",1,0,4));t.durationMs=float(controlNumber(j,"durationMs",800,1,600000));
    t.look=loadPhaseLook(j.value("look",nlohmann::json::object()));return t;
}
}
